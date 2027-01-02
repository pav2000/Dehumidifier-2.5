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

/** Проверяет манифест и управляет установкой веб-файлов во Flash. */

#include "web_install.h"
#include "app_diag.h"
#include "../Lib/SerialFlash/serial_flash_c.h"
#include <string.h>

#define ERASE_TIMEOUT_MS 180000U
#define SESSION_IDLE_MS 60000U

static const char markerName[] = ".web-ready"; /**< Имя файла маркера завершённой установки. */
static const uint32_t markerValue = 0x31424557U; /**< Значение маркера завершённой установки. */

static WebInstallState state; /**< Текущее состояние установки веб-файлов. */
static const char *nextFile; /**< Указатель на следующую запись манифеста. */
static uint32_t stateSince; /**< Метка последнего изменения состояния установки, мс. */
static uint32_t session; /**< Идентификатор текущего сеанса установки. */
static SfFile current; /**< Дескриптор записываемого файла. */
static uint32_t written; /**< Число записанных байтов текущего файла. */
static uint16_t installedFiles; /**< Число завершённых файлов установки. */

/**
 * @brief Разбирает размер файла из строки манифеста.
 * @param text Строка с размером файла.
 * @param value Выход для размера файла, байт.
 * @return true при корректном размере.
 */
bool WebInstall_ParseSize(const char *text, uint32_t *value)
{
    uint32_t n = 0;
    if (*text < '0' || *text > '9') return false;
    for (; *text; ++text) {
        if (*text < '0' || *text > '9') return false;
        uint32_t digit = (uint32_t)(*text - '0');
        if (n > (UINT32_MAX - digit) / 10U) return false;
        n = n * 10U + digit;
    }
    *value = n;
    return true;
}

/**
 * @brief Проверяет допустимость имени веб-файла.
 * @param name Имя файла, поля или сервера.
 * @return true при допустимом имени.
 */
bool WebInstall_FileName(const char *name)
{
    size_t length = 0;
    if (!name[0] || name[0] == '.') return false;
    for (; *name; ++name) {
        const char ch = *name;
        if (++length > WEB_INSTALL_NAME_LIMIT) return false;
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
            (ch >= '0' && ch <= '9') || ch == '.' || ch == '_' || ch == '-') continue;
        return false;
    }
    return true;
}

/**
 * @brief Разбирает очередную запись манифеста.
 * @param line Буфер данных для чтения или записи.
 * @param name Имя файла, поля или сервера.
 * @param size Размер буфера в байтах.
 * @return Указатель на следующую запись или NULL.
 */
static const char *manifestEntry(const char *line, char name[WEB_INSTALL_NAME_LIMIT + 1],
                                 uint32_t *size)
{
    const char *end = strchr(line, '\n');
    const char *space = strchr(line, ' ');
    if (!end || !space || space >= end || (size_t)(space - line) > WEB_INSTALL_NAME_LIMIT)
        return NULL;
    memcpy(name, line, (size_t)(space - line));
    name[space - line] = '\0';
    if (!WebInstall_FileName(name)) return NULL;
    char digits[11];
    size_t count = (size_t)(end - space - 1);
    if (!count || count >= sizeof(digits)) return NULL;
    memcpy(digits, space + 1, count);
    digits[count] = '\0';
    return WebInstall_ParseSize(digits, size) ? end + 1 : NULL;
}

/**
 * @brief Проверяет структуру и содержимое манифеста.
 * @param manifest Текст манифеста установки.
 * @param length Число обрабатываемых элементов или байтов.
 * @return true при корректном манифесте.
 */
bool WebInstall_ManifestValid(const char *manifest, size_t length)
{
    if (!length || length >= WEB_INSTALL_MANIFEST_LIMIT ||
        memchr(manifest, '\0', length) || manifest[length] != '\0') return false;

    SfLayout layout = {0};
    bool index = false;
    const char *line = manifest;
    while (*line) {
        char name[WEB_INSTALL_NAME_LIMIT + 1];
        uint32_t size;
        const char *next = manifestEntry(line, name, &size);
        if (!next || Sf_PlanFile(&layout, (uint32_t)strlen(name) + 1U, size) != SF_OK)
            return false;

        for (const char *previous = manifest; previous < line; previous = strchr(previous, '\n') + 1) {
            size_t previousLength = (size_t)(strchr(previous, ' ') - previous);
            if (previousLength == strlen(name) && !memcmp(previous, name, previousLength))
                return false;
        }

        if (!strcmp(name, "index.html")) index = size > 0;
        line = next;
    }
    return index && Sf_PlanFile(&layout, sizeof(markerName), sizeof(markerValue)) == SF_OK;
}

/**
 * @brief Переводит установку в состояние ошибки.
 * @param code Диагностический код результата.
 * @param detail Дополнительные данные диагностического события.
 * @return false для передачи отказа вызывающему коду.
 */
static bool InstallFailed(AppDiagCode code, uint32_t detail)
{
    state = WEB_INSTALL_FAILED;
    current = (SfFile){0};
    nextFile = NULL;
    AppDiag_Write(APP_DIAG_EVENT_INSTALL_RESULT, code, detail);
    return false;
}

/**
 * @brief Прерывает текущую установку.
 */
void WebInstall_Abort(void)
{
    if (WebInstall_Active()) InstallFailed(APP_DIAG_INSTALL_ABORT, installedFiles);
}

/**
 * @brief Регистрирует отказ внешней Flash при установке.
 * @param code Диагностический код результата.
 * @param status Код состояния операции.
 * @return false при отказе.
 */
static bool InstallFlashFailed(AppDiagCode code, SfStatus status)
{
    return InstallFailed(status == SF_CORRUPT ? APP_DIAG_SF_CORRUPT : code, (uint32_t)status);
}

/**
 * @brief Проверяет ход стирания и таймаут установки.
 * @param now Монотонная метка времени, мс.
 */
void WebInstall_Poll(uint32_t now)
{
    if (state == WEB_INSTALL_ERASING) {
        bool done;
        if (!Sf_PollReady(&done)) {
            InstallFlashFailed(APP_DIAG_SF_ERASE, SF_IO);
        } else if (now - stateSince >= ERASE_TIMEOUT_MS) {
            InstallFailed(APP_DIAG_SF_ERASE, 0);
        } else if (done) {
            state = WEB_INSTALL_READY;
            stateSince = now;
            AppDiag_Write(APP_DIAG_EVENT_INSTALL_ERASE, APP_DIAG_OK, 0);
        }
    } else if (state == WEB_INSTALL_READY && !current.address && now - stateSince >= SESSION_IDLE_MS) {
        WebInstall_Abort();
    }
}

/**
 * @brief Читает состояние установки.
 * @return Текущее состояние установки.
 */
WebInstallState WebInstall_State(void) { return state; }

/**
 * @brief Проверяет наличие активной установки.
 * @return true при активной установке.
 */
bool WebInstall_Active(void)
{
    return state == WEB_INSTALL_ERASING || state == WEB_INSTALL_READY;
}

/**
 * @brief Читает маркер завершённой установки.
 * @param file Дескриптор файла для чтения.
 * @param value Выход для значения маркера.
 * @return Код операции чтения.
 */
static SfStatus ReadMarker(const SfFile *file, uint32_t *value)
{
    return file->size == sizeof(*value) ? Sf_Read(file, 0, value, sizeof(*value)) : SF_INVALID;
}

/**
 * @brief Проверяет маркер установленных веб-файлов.
 * @return true при действительном маркере.
 */
bool WebInstall_Installed(void)
{
    SfFile file;
    if (!Sf_Capacity() || WebInstall_Active()) return false;
    uint32_t marker = 0;
    /* Маркер подтверждает только полностью завершённую установку. */
    SfStatus status = Sf_Open(markerName, &file);
    if (status == SF_OK) status = ReadMarker(&file, &marker);
    if (status == SF_OK && marker == markerValue) status = Sf_Open("index.html", &file);
    static AppDiagObservation metadata = { .seen = true };
    AppDiagCode code = status == SF_CORRUPT ? APP_DIAG_SF_CORRUPT :
                      status == SF_IO ? APP_DIAG_SF_READ : APP_DIAG_OK;
    AppDiag_Observe(&metadata, APP_DIAG_EVENT_WEB_METADATA, code,
                    code == APP_DIAG_OK ? 0U : (uint32_t)status);
    return status == SF_OK && marker == markerValue && file.size > 0;
}

/**
 * @brief Проверяет веб-файлы при запуске.
 * @return Диагностический код результата.
 */
AppDiagCode WebInstall_CheckStartup(void)
{
    uint8_t id[5];
    bool initialized = Sf_Init();
    uint32_t capacity = Sf_Capacity();
    AppDiag_Write(APP_DIAG_EVENT_FLASH_CAPACITY,
                  initialized && capacity ? APP_DIAG_OK : APP_DIAG_SF_INIT, capacity);
    if (!initialized || !capacity) return APP_DIAG_SF_INIT;

    bool identified = Sf_ReadId(id);
    AppDiag_Write(APP_DIAG_EVENT_FLASH_JEDEC, identified ? APP_DIAG_OK : APP_DIAG_SF_INIT,
                  identified ? ((uint32_t)id[0] << 16) | ((uint32_t)id[1] << 8) | id[2] : 0U);

    SfFile file;
    SfStatus status = Sf_Open(markerName, &file);
    AppDiagCode code = APP_DIAG_WEB_INCOMPLETE;
    uint32_t detail = (uint32_t)status;
    if (status == SF_BLANK)
    {
        code = APP_DIAG_OK;
        detail = APP_DIAG_WEB_EMPTY;
    }
    else if (status == SF_OK && file.size == sizeof(markerValue))
    {
        uint32_t value;
        status = ReadMarker(&file, &value);
        if (status == SF_OK && value == markerValue)
        {
            status = Sf_Open("index.html", &file);
            if (status == SF_OK && file.size > 0)
            {
                uint8_t firstByte;
                status = Sf_Read(&file, 0, &firstByte, sizeof(firstByte));
                if (status == SF_OK)
                {
                    code = APP_DIAG_OK;
                    detail = APP_DIAG_WEB_READY;
                }
            }
        }
    }
    if (status == SF_CORRUPT || status == SF_IO)
    {
        code = status == SF_CORRUPT ? APP_DIAG_SF_CORRUPT : APP_DIAG_SF_READ;
        detail = (uint32_t)status;
    }
    AppDiag_Write(APP_DIAG_EVENT_WEB_CHECK, code, detail);
    if (!identified) return APP_DIAG_SF_INIT;
    if (status == SF_CORRUPT || status == SF_IO) return code;
    return APP_DIAG_OK;
}

/**
 * @brief Начинает установку по манифесту.
 * @param manifest Текст манифеста установки.
 * @param now Монотонная метка начала установки, мс.
 * @param id Выход для идентификатора сеанса.
 * @return true при принятом запросе.
 */
bool WebInstall_Start(const char *manifest, uint32_t now, uint32_t *id)
{
    if (WebInstall_Active()) return false;
    installedFiles = 0;
    AppDiag_Write(APP_DIAG_EVENT_INSTALL_START, APP_DIAG_OK, 0);

    SfFile file;
    SfStatus status = Sf_Open(markerName, &file);
    if (status == SF_IO) return InstallFlashFailed(APP_DIAG_SF_READ, status);
    if (status == SF_OK && file.size == sizeof(markerValue)) {
        uint32_t value;
        status = ReadMarker(&file, &value);
        if (status != SF_OK) return InstallFlashFailed(APP_DIAG_SF_READ, status);
        if (value == markerValue)
        {
            status = Sf_ClearMarker(&file);
            if (status != SF_OK) return InstallFlashFailed(APP_DIAG_SF_WRITE, status);
            status = ReadMarker(&file, &value);
            if (status != SF_OK) return InstallFlashFailed(APP_DIAG_SF_READ, status);
            if (value != 0) return InstallFlashFailed(APP_DIAG_SF_WRITE, SF_IO);
        }
    }

    /* Стирание запускается после сброса старого маркера. */
    if (!Sf_EraseAll()) return InstallFlashFailed(APP_DIAG_SF_ERASE, SF_IO);

    state = WEB_INSTALL_ERASING;
    stateSince = now;
    nextFile = manifest;
    current = (SfFile){0};
    if (!session) session = now;
    if (!++session) ++session;
    *id = session;
    return true;
}

/**
 * @brief Проверяет идентификатор сеанса установки.
 * @param id Идентификатор сеанса установки.
 * @return true при совпадении.
 */
bool WebInstall_Session(uint32_t id)
{
    return id != 0 && id == session;
}

/**
 * @brief Сверяет файл с очередной записью манифеста.
 * @param name Имя файла, поля или сервера.
 * @param length Число обрабатываемых элементов или байтов.
 * @return true при совпадении.
 */
bool WebInstall_MatchFile(const char *name, uint32_t length)
{
    if (state != WEB_INSTALL_READY || current.address || !*nextFile) return false;
    char expected[WEB_INSTALL_NAME_LIMIT + 1];
    uint32_t size;
    return manifestEntry(nextFile, expected, &size) && length == size && !strcmp(name, expected);
}

/**
 * @brief Создаёт очередной файл во внешней Flash.
 * @return true при успешном создании.
 */
bool WebInstall_OpenFile(void)
{
    if (state != WEB_INSTALL_READY || current.address || !*nextFile) return false;
    char name[WEB_INSTALL_NAME_LIMIT + 1];
    uint32_t size;
    if (!manifestEntry(nextFile, name, &size))
        return InstallFailed(APP_DIAG_INSTALL_MANIFEST, 0);
    SfStatus status = Sf_Create(name, size);
    if (status != SF_OK) return InstallFlashFailed(APP_DIAG_SF_CREATE, status);
    status = Sf_Open(name, &current);
    if (status != SF_OK) return InstallFlashFailed(APP_DIAG_SF_READ, status);
    written = 0;
    return true;
}

/**
 * @brief Записывает очередной блок файла.
 * @param data Указатель на передаваемые данные.
 * @param count Число обрабатываемых элементов или байтов.
 * @return true при успешной записи.
 */
bool WebInstall_Write(const void *data, uint32_t count)
{
    if (state != WEB_INSTALL_READY || !current.address) return false;
    SfStatus status = Sf_Write(&current, written, data, count);
    if (status != SF_OK) return InstallFlashFailed(APP_DIAG_SF_WRITE, status);
    written += count;
    return true;
}

/**
 * @brief Завершает запись текущего файла.
 * @param now Монотонная метка времени, мс.
 * @return true при успешном завершении.
 */
bool WebInstall_EndFile(uint32_t now)
{
    if (!current.address || written != current.size) return false;
    nextFile = strchr(nextFile, '\n') + 1;
    current = (SfFile){0};
    stateSince = now;
    ++installedFiles;
    return true;
}

/**
 * @brief Подтверждает завершение установки и записывает маркер.
 * @return true при успешном завершении.
 */
bool WebInstall_Commit(void)
{
    if (state != WEB_INSTALL_READY || current.address || *nextFile) return false;
    SfFile file;
    SfStatus status = Sf_Create(markerName, sizeof(markerValue));
    if (status != SF_OK) return InstallFlashFailed(APP_DIAG_SF_CREATE, status);
    status = Sf_Open(markerName, &file);
    if (status != SF_OK) return InstallFlashFailed(APP_DIAG_SF_READ, status);
    status = Sf_Write(&file, 0, &markerValue, sizeof(markerValue));
    if (status != SF_OK) return InstallFlashFailed(APP_DIAG_SF_WRITE, status);
    uint32_t value;
    status = ReadMarker(&file, &value);
    if (status != SF_OK) return InstallFlashFailed(APP_DIAG_SF_READ, status);
    if (value != markerValue) return InstallFlashFailed(APP_DIAG_SF_WRITE, SF_IO);
    state = WEB_INSTALL_IDLE;
    nextFile = NULL;
    AppDiag_Write(APP_DIAG_EVENT_INSTALL_RESULT, APP_DIAG_OK, installedFiles);
    return true;
}

const char WebInstall_PageHead[] =
"<!doctype html><html lang='ru'><meta charset='utf-8'>"
"<meta name='viewport' content='width=device-width,initial-scale=1'>"
"<title>Установка веб-интерфейса · Осушитель 2.5</title><style>"
"*{box-sizing:border-box}body{margin:0;padding:24px 12px;background:#eaf0f6;color:#111d36;"
"font:16px system-ui,sans-serif}main{max-width:660px;margin:auto;background:#fff;border:1px solid #bac6d3;"
"border-radius:12px;padding:24px 30px}h1,header,footer{text-align:center}h1{font-size:2rem;margin:0}"
"header p{margin:2px 0 22px;color:#42516a}#drop{border:2px dashed #1769dc;border-radius:10px;"
"text-align:center;background:#edf5ff;padding:14px;color:#15264b}#drop.hot{background:#d2e7ff}"
"#drop b{display:block;font-size:1.15rem}#drop span{display:block;margin:4px}button{font:inherit;"
"font-weight:700;cursor:pointer;border:1px solid #1769dc;border-radius:6px;padding:8px 14px}"
"#pick{background:white;color:#095ac6}#go{width:100%;color:white;background:#096de6}"
"button:disabled{opacity:.55;cursor:default}#files{list-style:none;padding:0;margin:14px 0}"
"#files li{display:flex;justify-content:space-between;gap:12px;padding:8px 12px;border:1px solid #d5deea;"
"overflow-wrap:anywhere}#files li+li{border-top:0}#files li span:last-child{white-space:nowrap}"
".hint,#status,footer{color:#42516a}footer{margin-top:12px;font-size:.85rem}progress{width:100%}"
"#diag-log{height:15rem;overflow:auto;margin:0 0 12px;padding:10px 12px;border:1px solid #d5deea;"
"border-radius:8px;background:#f4f8fc;white-space:pre-wrap;overflow-wrap:anywhere}"
".log-actions{display:flex;flex-wrap:wrap;align-items:center;gap:8px}"
".log-actions button{background:white;color:#095ac6}"
"[hidden]{display:none}@media(max-width:480px){main{padding:18px}body{padding:10px}}"
"</style><main><header><h1>Осушитель 2.5</h1><p>Установка веб-интерфейса</p></header>"; /**< Начальная часть HTML страницы установки. */

const char WebInstall_PageScript[] =
"</main><script>"
"const $=id=>document.getElementById(id),drop=$('drop'),input=$('input'),pick=$('pick'),"
"go=$('go'),list=$('files'),status=$('status'),progress=$('progress');"
"let files=[],running=false,queue=Promise.resolve();"
"function select(items){if(running)return;files=Array.from(items);list.replaceChildren();"
"for(const f of files){const li=document.createElement('li'),n=document.createElement('span'),"
"s=document.createElement('span');n.textContent=f.name;s.textContent=(f.size/1024).toLocaleString('ru',"
"{maximumFractionDigits:1})+' КБ';li.append(n,s);list.append(li)}"
"go.disabled=!files.length;status.textContent='';progress.hidden=true}"
"pick.onclick=()=>input.click();input.onchange=()=>select(input.files);"
"drop.ondragover=e=>{e.preventDefault();if(!running)drop.classList.add('hot')};"
"drop.ondragleave=()=>drop.classList.remove('hot');"
"drop.ondrop=e=>{e.preventDefault();drop.classList.remove('hot');select(e.dataTransfer.files)};"
"function fetchText(url,options){const job=queue.then(async()=>{"
"await new Promise(r=>setTimeout(r,80));"
"const r=await fetch(url,{...options,cache:'no-store',signal:AbortSignal.timeout(120000)});"
"const text=await r.text();if(!r.ok)throw Error(text||('HTTP '+r.status));return text});"
"queue=job.catch(()=>{});return job}"
"function request(path,token,body){return fetchText('/install/'+path,{method:body===undefined?'GET':'POST',"
"headers:{'X-Web-Install':token},body})}"
"const log=$('diag-log'),logRefresh=$('diag-refresh'),logClear=$('diag-clear'),"
"logSave=$('diag-save'),logStatus=$('diag-status');"
"async function updateLog(action='refresh'){if(logRefresh.disabled)return;"
"logRefresh.disabled=logClear.disabled=logSave.disabled=true;"
"logStatus.textContent=action==='clear'?'Очистка…':'Загрузка…';"
"try{if(action==='clear'){await fetchText('/api/diag/clear',{method:'POST',"
"headers:{'Content-Type':'application/vnd.podval.diag-clear'}});log.textContent='Журнал пуст.'}"
"const text=await fetchText('/api/diag',{method:'GET'});"
"if(action==='save'){const link=document.createElement('a'),"
"url=URL.createObjectURL(new Blob([text],{type:'text/plain;charset=utf-8'}));"
"link.href=url;link.download='log.txt';link.click();setTimeout(()=>URL.revokeObjectURL(url),1000)}"
"else{log.textContent=text||'Журнал пуст.';log.scrollTop=log.scrollHeight}logStatus.textContent=''}"
"catch{logStatus.textContent='Не удалось выполнить операцию с журналом.'}"
"finally{logRefresh.disabled=logClear.disabled=logSave.disabled=false}}"
"logRefresh.onclick=()=>updateLog();logClear.onclick=()=>updateLog('clear');"
"logSave.onclick=()=>updateLog('save');updateLog();"
"go.onclick=async()=>{if(running||!files.length)return;running=true;go.disabled=pick.disabled=true;"
"try{if(!files.some(f=>f.name==='index.html'&&f.size))throw Error('Добавьте непустой index.html.');"
"if(files.some(f=>!f.name.match(/^[A-Za-z0-9_-][A-Za-z0-9_.-]{0,94}$/)))"
"throw Error('В именах файлов используйте латиницу, цифры, точку, дефис или подчёркивание.');"
"const manifest=files.map(f=>f.name+' '+f.size+'\\n').join('');"
"status.textContent='Стирание внешней Flash…';const token=await request('start','begin',manifest);"
"while(true){const phase=await request('status',token);if(phase==='ready')break;"
"if(phase!=='erasing')throw Error('Стирание не завершилось.');"
"await new Promise(r=>setTimeout(r,500))}"
"progress.max=files.length;progress.value=0;progress.hidden=false;"
"for(const [i,f] of files.entries()){status.textContent='Запись файла '+(i+1)+' из '+files.length+': '+f.name;"
"await request('file/'+encodeURIComponent(f.name),token,f);progress.value=i+1}"
"await request('finish',token,'');status.textContent='Установка завершена. ';"
"const link=document.createElement('a');link.href='/';link.textContent='Открыть интерфейс';status.append(link);"
"}catch(e){status.textContent='Установка прервана: '+e.message;"
"}finally{running=false;go.disabled=pick.disabled=false}};"
"</script></html>"; /**< Сценарий страницы установки файлов. */
