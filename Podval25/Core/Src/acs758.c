/*
 * Copyright (c) 2016-2026 by Pavel Panfilov <firstlast2007@gmail.com>  telegram @pav20000
 * "Осушитель 2.5" устройство для осушения (уменьшения) влажности помещений.
 * This file is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public
 * License as published by the Free Software Foundation; either
 * version 3.0 of the License, or (at your option) any later version.
 *
 * This file is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.See the
 * GNU General Public License for more details.
 */

/**
 * Измерение переменного тока вентилятора датчиком ACS758-050B.
 *
 * При питании 5 В чувствительность датчика составляет 40 мВ/А.
 * Нулевому току соответствует примерно половина напряжения питания.
 * При опорном напряжении 3,33 В на 1 А приходится всего 49 кодов АЦП.
 * Изменение нуля на 4 мВ даёт ошибку порядка 100 мА при постоянной
 * поправке. На положение нуля влияют питание и прогрев устройства.
 *
 * TIM2 запускает ADC2 на входе PA0 через каждые 125 мкс.
 * При частоте 8 кГц на период сети 50 Гц приходится 160 отсчётов.
 * Отдельный АЦП позволяет сохранить ручное измерение через ADC1.
 * Канал DMA1 для ADC1 занят захватом сигналов DHT22 через TIM4.
 * Время между прерываниями проверяется по счётчику тактов ядра.
 *
 * Одиночный выброс между двумя близкими соседями заменяется
 * их средним. Для этого обработка задержана на один отсчёт.
 * Фильтр Баттерворта второго порядка с частотой среза 300 Гц
 * подавляет высокочастотные помехи. История фильтра сохраняется
 * между окнами. Начальные значения берутся из первого отсчёта.
 * Коэффициенты имеют 24 дробных бита, состояние фильтра — 12.
 * Для суммирования сохраняются шесть дробных битов кода АЦП.
 *
 * Каждые 100 мс накапливаются сумма S и сумма квадратов Q.
 * Среднее S/N по N = 800 точкам задаёт ноль именно этого окна.
 * Пять периодов симметричного тока дают близкое к нулю среднее.
 * Постоянная составляющая тока исключается вместе со смещением.
 * Измеритель предназначен для переменного тока сети 50 Гц.
 * При отклонении частоты от номинала возможна остаточная ошибка.
 *
 * Величина N·Q − S² равна дисперсии, умноженной на N².
 * За 500 мс объединяются мощности пяти независимых окон.
 * Ноль каждого окна удаляется до сложения мощностей, поэтому
 * медленный дрейф между окнами не добавляется к показанию RMS.
 * Для вычислений не требуется хранить массив из 4000 отсчётов.
 * В прерывании используются целые числа и 64-битные накопители.
 * Корень и перевод в миллиамперы выполняются вне прерывания.
 *
 * Номинальное отношение нуля к чувствительности равно 62,5 А.
 * Деление RMS в кодах на средний ноль всей серии уменьшает влияние
 * изменений питания датчика и опорного напряжения микроконтроллера.
 * Поправка предполагает прямое подключение выхода через RC-цепь.
 * Коэффициент усиления проверяется по эталонному измерителю тока.
 *
 * Пропуск, насыщение АЦП или чрезмерное число выбросов делают
 * серию недостоверной. После переключения реле требуется полная
 * серия в новом состоянии. Устаревший результат не заменяется нулём.
 * После остановки двигателя фон рассчитывается для диагностики.
 * Из рабочего показания мощность фона не вычитается.
 *
 * На плате с RC-цепью 390 Ом и 0,1 мкФ при выключенном вентиляторе
 * записано 260 блоков по 1200 отсчётов на частоте 8 кГц.
 * В спектре выделялись составляющие 1 и 3 кГц. При обработке
 * записей на компьютере средний фон составил 39,15 мА до фильтра
 * и 9,77 мА после ФНЧ 300 Гц. На частоте 4 кГц с тем же фильтром
 * получено 12,64 мА. ФНЧ 150 Гц снизил фон до 7,08 мА, но пропустил
 * только 71 % амплитуды третьей гармоники вместо 97 % при 300 Гц.
 * Эти измерения характеризуют шум без нагрузки. Точность под
 * нагрузкой и пороги контроля двигателя требуют отдельной проверки.
 */

#include "acs758.h"
#include "dwt_delay.h"
#include <stdlib.h>

#define ACS_N 800U       /**< Отсчётов за 100 мс. */
#define ACS_WINDOWS 5U   /**< Окон в одной серии. */
#define ACS_MAX_AGE 650U /**< Допустимый возраст результата, мс. */
#define ACS_GAIN 1000U   /**< Поправка чувствительности, тысячные доли. */

/** Данные одной серии для передачи из прерывания. */
typedef struct
{
    uint64_t power;    /**< Сумма N·Q − S² по окнам. */
    uint32_t total;    /**< Сумма отсчётов серии в формате Q6. */
    uint32_t seq;      /**< Номер серии. */
    uint32_t tick;     /**< Момент завершения, мс. */
    uint32_t gaps;     /**< Накопленные нарушения периода. */
    uint32_t rejected; /**< Накопленные отказы. */
    uint16_t spikes;   /**< Исправленные одиночные импульсы. */
    bool valid;        /**< Все окна прошли проверку. */
} AcsBatch;

/** История фильтра и накопители обработчика прерывания. */
typedef struct
{
    int left;           /**< Предыдущий исправленный отсчёт. */
    int mid;            /**< Проверяемый отсчёт. */
    int x1;             /**< Предыдущий вход ФНЧ, код АЦП. */
    int x2;             /**< Вход ФНЧ два такта назад, код АЦП. */
    int y1;             /**< Предыдущий выход ФНЧ в формате Q12. */
    int y2;             /**< Выход ФНЧ два такта назад в формате Q12. */
    uint32_t last;      /**< Предыдущая метка DWT, такты. */
    uint32_t n;         /**< Число точек в окне. */
    uint32_t sum;       /**< Сумма окна в формате Q6. */
    uint64_t squares;   /**< Сумма квадратов окна в формате Q12. */
    uint64_t power;     /**< Суммарная мощность с масштабом N². */
    uint32_t total;     /**< Сумма серии в формате Q6. */
    unsigned windows;   /**< Завершённые окна. */
    unsigned primed;    /**< Число заполненных позиций проверки выбросов. */
    uint16_t spikes;    /**< Исправленные выбросы серии. */
    bool bad;           /**< Ошибка в текущей серии. */
} AcsState;

static AcsState s; /**< Состояние цифровой обработки в прерывании. */
static volatile AcsBatch batch; /**< Последняя законченная серия ADC2. */
static AcsDiagnostic report; /**< Снимок для задач управления и сети. */
static uint32_t switchTick; /**< Время последнего переключения реле, мс. */
static volatile bool transition; /**< Реле изменило состояние внутри серии. */
static uint16_t background[16]; /**< Последние значения RMS покоя по кольцу, мА. */
static unsigned cursor; /**< Индекс следующей записи фона. */
static unsigned filled; /**< Число доступных значений фона. */

/** @brief Настраивает TIM2 и ADC2 на PA0. @return true при успешном запуске. */
bool AcsStart(void)
{
    s = (AcsState){0};
    batch = (AcsBatch){0};
    report = (AcsDiagnostic){0};
    switchTick = HAL_GetTick();
    transition = false;
    cursor = filled = 0;
#ifndef ACS_HOST_TEST
    ADC_HandleTypeDef adc = {0};
    adc.Instance = ADC2;
    adc.Init.NbrOfConversion = 1;
    adc.Init.ExternalTrigConv = ADC_EXTERNALTRIGCONV_T2_CC2;
    __HAL_RCC_ADC2_CLK_ENABLE();
    if (HAL_ADC_Init(&adc) != HAL_OK ||
        HAL_ADCEx_Calibration_Start(&adc) != HAL_OK) return false;
    ADC2->SMPR2 = ADC_SMPR2_SMP0;
    ADC2->SQR3 = 0;
    ADC2->SR = 0;
    ADC2->CR1 = ADC_CR1_EOCIE;
    ADC2->CR2 = ADC_EXTERNALTRIGCONV_T2_CC2 | ADC_CR2_EXTTRIG | ADC_CR2_ADON;
    HAL_NVIC_SetPriority(ADC1_2_IRQn, 8, 0);
    HAL_NVIC_EnableIRQ(ADC1_2_IRQn);
    __HAL_RCC_TIM2_CLK_ENABLE();
    /* 72 МГц / 72 / 125. PA1 остаётся обычным GPIO выбора Flash. */
    TIM2->PSC = 71;
    TIM2->ARR = 124;
    TIM2->CCR2 = 62;
    TIM2->CCMR1 = TIM_CCMR1_OC2M_1 | TIM_CCMR1_OC2M_2;
    TIM2->CCER = TIM_CCER_CC2E;
    TIM2->EGR = TIM_EGR_UG;
    TIM2->CR1 = TIM_CR1_CEN;
#endif
    return true;
}

/** @brief Сбрасывает достоверность серии при переключении реле под блокировкой IRQ. */
void AcsRelayChanged(void)
{
    switchTick = HAL_GetTick();
    if (FLAG_FAN_CHECK) {
        report.before10 = batch.valid && report.valid && switchTick-report.tick <= ACS_MAX_AGE
                        ? report.zero10 : 0;
    }
    transition = true;
    batch.valid = false;
    report.valid = false;
}

/**
 * @brief Фильтрует один отсчёт на частоте 8 кГц.
 * @param x Код ADC2 после проверки выбросов.
 * @return Выход ФНЧ в формате Q6.
 */
static uint32_t LowPass(int x)
{
    /* Коэффициенты Q24 согласованы для единичного усиления постоянного сигнала. */
    int64_t acc = 198939LL * ((x + 2*s.x1 + s.x2) * 4096)
                + 28004581LL * s.y1 - 12023121LL * s.y2;
    int y = (int)((acc + (1LL << 23)) >> 24);
    s.x2 = s.x1;
    s.x1 = x;
    s.y2 = s.y1;
    s.y1 = y;
    if (y < 0 || y > 4095*4096) { s.bad = true; return 0; }
    return (uint32_t)(y + 32) >> 6;
}

/**
 * @brief Проверяет интервал, исправляет выброс и накапливает мощность.
 * @param right Новый 12-разрядный отсчёт.
 * @param now Время прерывания в тактах ядра.
 */
#ifndef ACS_HOST_TEST
static
#endif
void AcsSample(int right, uint32_t now)
{
    if (s.primed && now - s.last > 13500U) { ++batch.gaps; s.bad = true; }
    s.last = now;
    if (right <= 16 || right >= 4079) s.bad = true;
    if (s.primed < 2) {
        if (!s.primed) {
            s.x1 = s.x2 = right;
            s.y1 = s.y2 = right * 4096;
        }
        s.left = s.mid;
        s.mid = right;
        ++s.primed;
        return;
    }
    int x = s.mid;
    if (abs(s.left-right) < 10 && abs(2*x-s.left-right) > 40) {
        x = (s.left + right) / 2;
        ++s.spikes;
    }
    if (abs(x-s.left) > 200) s.bad = true;
    s.left = x;
    s.mid = right;
    uint32_t v = LowPass(x);
    s.sum += v;
    s.squares += (uint64_t)v*v;
    if (++s.n != ACS_N) return;

    if (s.sum < ACS_N*64U*1000U || s.sum > ACS_N*64U*3800U) s.bad = true;
    s.power += ACS_N*s.squares - (uint64_t)s.sum*s.sum;
    s.total += s.sum;
    s.n = s.sum = 0;
    s.squares = 0;
    if (++s.windows != ACS_WINDOWS) return;

    batch.valid = !transition && !s.bad && s.spikes <= 20;
    if (!batch.valid) ++batch.rejected;
    batch.power = s.power;
    batch.total = s.total;
    batch.tick = HAL_GetTick();
    batch.spikes = s.spikes;
    ++batch.seq;
    transition = false;
    s.windows = s.total = s.spikes = 0;
    s.power = 0;
    s.bad = false;
}

#ifndef ACS_HOST_TEST
/** @brief Читает только ADC2 на общем векторе прерывания двух АЦП. */
void ADC1_2_IRQHandler(void)
{
    uint32_t start = DWT->CYCCNT;
    if (ADC2->SR & ADC_SR_EOC) {
        int raw = ADC2->DR;
        AcsSample(raw, start);
    }
    AppCpu_IrqEnd(start);
}
#endif

/** @brief Вычисляет целый корень. @param v Подкоренное значение. @return Корень с округлением вниз. */
static uint32_t AcsRoot(uint64_t v)
{
    uint32_t root = 0;
    for (uint32_t bit = 1U << 31; bit; bit >>= 1) {
        uint32_t trial = root | bit;
        if ((uint64_t)trial*trial <= v) root = trial;
    }
    return root;
}


/**
 * @brief Переводит снимок серии в физические единицы вне критической секции.
 * @param b Снимок накопителей ADC2.
 * @param a Результат с сохранением статистики фона и параметров реле.
 */
static void AcsConvert(const AcsBatch *b, AcsDiagnostic *a)
{
    a->seq = b->seq;
    a->tick = b->tick;
    a->gaps = b->gaps;
    a->rejected = b->rejected;
    a->spikes = b->spikes;
    a->valid = b->valid && HAL_GetTick() - b->tick <= ACS_MAX_AGE;
    if (a->valid) {
        uint64_t scale = (uint64_t)ACS_N * ACS_WINDOWS * 64;
        a->zero10 = ((uint64_t)b->total * APP_UREF_VCC * 10U + scale*4095/2) / (scale*4095);
        uint64_t numerator = 62500ULL * ACS_GAIN * AcsRoot(ACS_WINDOWS*b->power);
        uint64_t divisor = 1000ULL * b->total;
        uint32_t ma = (numerator + divisor/2) / divisor;
        a->valid = ma <= UINT16_MAX;
        a->rms = a->valid ? ma : 0;
    }
}

/** @brief Публикует RMS и обновляет отдельную статистику покоя через 5 с после остановки. */
void AcsPublish(void)
{
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    AcsBatch b = batch;
    __set_PRIMASK(mask);
    if (b.seq == report.seq) return;

    AcsDiagnostic a = report;
    AcsConvert(&b, &a);
    if (a.valid) {
        uint32_t ma = a.rms;
        if (a.valid && !FLAG_FAN_CHECK && b.tick - switchTick >= 5500U && ma < 100U) {
            background[cursor] = ma;
            cursor = (cursor+1) % 16;
            if (filled < 16) ++filled;
            uint32_t power = 0;
            for (unsigned i=0; i<filled; ++i) power += background[i]*background[i];
            a.noise = AcsRoot(power/filled);
            a.ready = filled == 16;
        }
    }
    mask = __get_PRIMASK();
    __disable_irq();
    report = a;
    __set_PRIMASK(mask);
}

/**
 * @brief Передаёт согласованный снимок, исключая просроченные данные.
 * @param out Приёмник результата.
 */
void Control_ReadAcsDiagnostic(AcsDiagnostic *out)
{
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    AcsBatch latest = batch;
    *out = report;
    out->fan = FLAG_FAN_CHECK;
    out->automatic = APP_GETBIT(setting.flag, fAUTO);
    __set_PRIMASK(mask);

    /* Запрос может опередить задачу управления. Чтение не изменяет историю фона. */
    if (latest.seq != out->seq) AcsConvert(&latest, out);
    if (!latest.valid || HAL_GetTick() - out->tick > ACS_MAX_AGE) out->valid = false;
}
