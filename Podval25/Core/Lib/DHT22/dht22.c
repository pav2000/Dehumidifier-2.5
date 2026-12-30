/*
 * dht22.c — см. dht22.h
 */
#include "dht22.h"
#include "dwt_delay.h"

#define DHT22_LEVEL_TIMEOUT_US  150U

static void DHT22_SetOutput(const DHT22_Handle *h)
{
    GPIO_InitTypeDef cfg = {0};
    cfg.Pin   = h->pin;
    cfg.Mode  = GPIO_MODE_OUTPUT_OD;
    cfg.Pull  = GPIO_NOPULL;
    cfg.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(h->port, &cfg);
}

static void DHT22_SetInputPullUp(const DHT22_Handle *h)
{
    GPIO_InitTypeDef cfg = {0};
    cfg.Pin  = h->pin;
    cfg.Mode = GPIO_MODE_INPUT;
    cfg.Pull = GPIO_PULLUP;
    HAL_GPIO_Init(h->port, &cfg);
}

static uint8_t DHT22_Bits2Byte(const uint8_t data[8])
{
    uint8_t v = 0;
    int i;
    for (i = 0; i < 8; i++)
    {
        v = (uint8_t)(v + (data[i] << (7 - i)));
    }
    return v;
}

static int DHT22_Parse(const uint8_t data[40], int16_t *ptemperature, int16_t *phumidity)
{
    uint8_t humidity     = DHT22_Bits2Byte(data);
    uint8_t humidity2    = DHT22_Bits2Byte(data + 8);
    uint8_t temperature  = DHT22_Bits2Byte(data + 16);
    uint8_t temperature2 = DHT22_Bits2Byte(data + 24);
    uint8_t check        = DHT22_Bits2Byte(data + 32);
    uint8_t expect       = (uint8_t)(humidity + humidity2 + temperature + temperature2);

    if (check != expect)
    {
        return DHT22_ErrDataChecksum;
    }

    *ptemperature = (int16_t)((temperature << 8) | temperature2);
    *phumidity    = (int16_t)((humidity << 8) | humidity2);
    return DHT22_ErrSuccess;
}

/* Кадр содержит спад ответа, спад начала данных и 40 спадов конца бита.
 * Подъёмы также включают отпускание линии и конец завершающего импульса. */
#define DHT22_FALL_COUNT 42U
#define DHT22_RISE_COUNT 43U
#define DHT22_FRAME_TIMEOUT_US 6000U

static uint16_t s_falls[DHT22_FALL_COUNT];
static uint16_t s_rises[DHT22_RISE_COUNT];

static void DHT22_StartCaptureDma(DMA_Channel_TypeDef *channel,
                                  volatile uint32_t *capture,
                                  uint16_t *edges, uint32_t count)
{
    channel->CPAR = (uintptr_t)capture;
    channel->CMAR = (uintptr_t)edges;
    channel->CNDTR = count;
    channel->CCR = DMA_CCR_MINC | DMA_CCR_PSIZE_0 | DMA_CCR_MSIZE_0 | DMA_CCR_EN;
}

static int DHT22_CheckPulse(uint16_t start, uint16_t end, unsigned min, int error)
{
    uint16_t width = end - start;
    if (width >= min && width < DHT22_LEVEL_TIMEOUT_US) { return DHT22_ErrSuccess; }
    return ((int)(width > UINT8_MAX ? UINT8_MAX : width) << 8) | error;
}

static int DHT22_Sample(const DHT22_Handle *h, uint8_t data[40])
{
    /* TIM4 CH1/CH2 используют DMA1 Channel 1/4. Оба канала захвата
     * слушают TI1 (PB6) или TI2 (PB7) с одинаковым фильтром помех. */
    TIM4->CCMR1 = (TIM_CCMR1_IC1F | TIM_CCMR1_IC2F) | ((h->pin == GPIO_PIN_6)
        ? TIM_CCMR1_CC1S_0 | TIM_CCMR1_CC2S_1
        : TIM_CCMR1_CC1S_1 | TIM_CCMR1_CC2S_0);

    HAL_GPIO_WritePin(h->port, h->pin, GPIO_PIN_RESET);
    DHT22_SetOutput(h);
    DWT_DelayUs(1200);

    TIM4->SR = 0;
    DMA1->IFCR = DMA_IFCR_CGIF1 | DMA_IFCR_CGIF4;
    DHT22_StartCaptureDma(DMA1_Channel1, &TIM4->CCR1, s_falls, DHT22_FALL_COUNT);
    DHT22_StartCaptureDma(DMA1_Channel4, &TIM4->CCR2, s_rises, DHT22_RISE_COUNT);
    TIM4->DIER = TIM_DIER_CC1DE | TIM_DIER_CC2DE;
    TIM4->CCER = TIM_CCER_CC1E | TIM_CCER_CC1P | TIM_CCER_CC2E;
    uint32_t start = DWT_Cycles();
    DHT22_SetInputPullUp(h);

    while (DMA1_Channel1->CNDTR != 0U || DMA1_Channel4->CNDTR != 0U)
    {
        if (DWT_ElapsedUs(start) >= DHT22_FRAME_TIMEOUT_US) { break; }
    }
    TIM4->CCER = 0;
    TIM4->DIER = 0;
    DMA1_Channel1->CCR = 0;
    DMA1_Channel4->CCR = 0;
    unsigned falls = DHT22_FALL_COUNT - DMA1_Channel1->CNDTR;
    unsigned rises = DHT22_RISE_COUNT - DMA1_Channel4->CNDTR;
    __DMB();

    if (falls < 1U || rises < 2U) { return 0xFF00 | DHT22_ErrStartLow; }
    int error = DHT22_CheckPulse(s_falls[0], s_rises[1], 30U, DHT22_ErrStartLow);
    if (error != 0) { return error; }
    if (falls < 2U) { return 0xFF00 | DHT22_ErrStartHigh; }
    error = DHT22_CheckPulse(s_rises[1], s_falls[1], 50U, DHT22_ErrStartHigh);
    if (error != 0) { return error; }

    for (unsigned j = 0; j < 40; ++j)
    {
        if (rises <= j + 2U) { return 0xFF00 | DHT22_ErrDataLow; }
        error = DHT22_CheckPulse(s_falls[j + 1U], s_rises[j + 2U], 24U, DHT22_ErrDataLow);
        if (error != 0) { return error; }
        if (falls <= j + 2U) { return 0xFF00 | DHT22_ErrDataRead; }
        error = DHT22_CheckPulse(s_rises[j + 2U], s_falls[j + 2U], 11U, DHT22_ErrDataRead);
        if (error != 0) { return error; }

        uint16_t width = s_falls[j + 2U] - s_rises[j + 2U];
        data[j] = (width > 40U) ? 1U : 0U;
    }

    if (rises < DHT22_RISE_COUNT) { return 0xFF00 | DHT22_ErrDataEOF; }
    return DHT22_CheckPulse(s_falls[41], s_rises[42], 24U, DHT22_ErrDataEOF);
}

void DHT22_Init(DHT22_Handle *h, GPIO_TypeDef *port, uint16_t pin)
{
    h->port = port;
    h->pin  = pin;
    DHT22_SetInputPullUp(h);

    __HAL_RCC_TIM4_CLK_ENABLE();
    __HAL_RCC_DMA1_CLK_ENABLE();
    uint32_t timerClock = HAL_RCC_GetPCLK1Freq();
    if ((RCC->CFGR & RCC_CFGR_PPRE1) != RCC_CFGR_PPRE1_DIV1)
    {
        timerClock *= 2U;
    }
    TIM4->PSC = timerClock / 1000000U - 1U;
    TIM4->ARR = UINT16_MAX;
    TIM4->EGR = TIM_EGR_UG;
    TIM4->CR1 = TIM_CR1_CEN;
}

int DHT22_Read(DHT22_Handle *h, float *temperature, float *humidity)
{
    uint8_t data[40];
    int16_t rawTemp = 0;
    int16_t rawHum  = 0;
    int     ret;

    ret = DHT22_Sample(h, data);
    if ((ret & 0xFF) != DHT22_ErrSuccess)
    {
        return ret;
    }

    ret = DHT22_Parse(data, &rawTemp, &rawHum);
    if (ret != DHT22_ErrSuccess)
    {
        return ret;
    }

    int tenths = rawTemp & 0x7FFF;
    if (rawTemp & 0x8000) { tenths = -tenths; }
    if (tenths < -400 || tenths > 800 || rawHum < 0 || rawHum > 1000)
    {
        return DHT22_ErrRange;
    }
    if (rawTemp == 0 && rawHum == 0) { return DHT22_ErrZeroSamples; }
    if (temperature) { *temperature = (float)tenths / 10.0f; }
    if (humidity) { *humidity = (float)rawHum / 10.0f; }
    return DHT22_ErrSuccess;
}
