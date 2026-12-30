'use strict';

const byId = id => document.getElementById(id);
const write = (id, value) => { byId(id).textContent = value; };
const number = new Intl.NumberFormat('ru-RU', { maximumFractionDigits: 2 });
const fixed = (value, units) => `${number.format(value / 100)} ${units}`;
const modes = ['Выключено', 'Вытяжка', 'Охлаждение', 'Осушение (3 °C / 0,3 г/м³)',
  'Осушение (3 °C / 0,6 г/м³)', 'Осушение (4 °C / 0,4 г/м³)',
  'Осушение (4 °C / 0,8 г/м³)', 'Осушение (5 °C / 0,8 г/м³)'];
const flags = { TFT_180: 0, TFT_OFF: 1, DHCP: 2, NTP: 3, UPDATE: 4, BEEP: 5, TEST: 6, AUTO: 8, TFT_RST: 9 };
const fields = ['mode', 'IP', 'DNS', 'gateway', 'mask', 'ntpServer', 'timezone', 'CONST', 'CurMin', 'eTIN', 'eTOUT', 'eHIN', 'eHOUT', 'AVG'];
const ipFields = ['IP', 'DNS', 'gateway', 'mask'];
const form = byId('settings-form');
const input = name => form.elements.namedItem(name);
let latestStatus;
let history;
let saved;
let editing = false;
let saving = false;
let refreshJob;
let settingsJob;
let requestQueue = Promise.resolve();

function request(path, options, responseType = 'json') {
  // The firmware serves HTTP through one W5500 socket.
  const job = requestQueue.then(async () => {
    await new Promise(resolve => setTimeout(resolve, 80));
    const response = await fetch('/api/' + path, { ...options, signal: AbortSignal.timeout(8000) });
    if (!response.ok) throw new Error(`HTTP ${response.status}`);
    return options?.method === 'POST' ? null : response[responseType]();
  });
  requestQueue = job.catch(() => {});
  return job;
}

// Формула Магнуса над водой. API передаёт сотые доли °C и %.
function dewPoint(temp, rel) {
  if (!Number.isFinite(temp) || !Number.isFinite(rel) || rel <= 0 || rel > 10000) return null;
  const t = temp / 100;
  const gamma = Math.log(rel / 10000) + 17.62 * t / (243.12 + t);
  return 243.12 * gamma / (17.62 - gamma);
}

// FanReason из control_policy.h. Старая прошивка не передаёт поле.
function fanReason(status) {
  switch (status.fanReason) {
    case 0: return 'Ожидание следующего замера';
    case 1: return 'Устройство отключено в настройках';
    case 2: return 'Постоянная вытяжка';
    case 3: return 'Охлаждение наружным воздухом';
    case 4: return 'Температура подвала достигла нижнего порога';
    case 5: return 'Недостаточный перепад температур';
    case 6: return 'Осушение наружным воздухом';
    case 7: return 'Наружный воздух не суше воздуха в подвале';
    case 8: return 'Недостаточная разница абсолютной влажности';
    case 9: return status.fan ? 'Ошибка датчика, работа продолжается до повторной проверки' :
      'Нет достоверных показаний датчиков';
    case 10: return 'Проверка вентилятора';
    case 11: return 'Приоритет нагрева';
    default: return '';
  }
}

function showSensor(side, sample) {
  const [temp, rel, abs, error, , valid] = sample;
  write(side + '-temp', valid ? fixed(temp, '°C') : '—');
  write(side + '-rel', valid ? fixed(rel, '%') : '—');
  write(side + '-abs', valid ? fixed(abs, 'г/м³') : '—');
  const dew = valid && !error ? dewPoint(temp, rel) : null;
  write(side + '-dew', dew === null ? '—' : number.format(Math.round(dew * 10) / 10 || 0) + ' °C');
  write(side + '-health', error ? 'Ошибка 0x' + error.toString(16).toUpperCase() :
    valid ? 'В норме' : 'Ожидание замера');
  byId(side + '-health').classList.toggle('error', Boolean(error));
}

function uptime(seconds) {
  const days = Math.floor(seconds / 86400);
  const hours = Math.floor(seconds / 3600) % 24;
  const minutes = Math.floor(seconds / 60) % 60;
  return [days && `${days} д`, hours && `${hours} ч`, `${minutes} мин`].filter(Boolean).join(' ');
}

function showStatus(status) {
  const { inside, outside } = status;
  showSensor('inside', inside);
  showSensor('outside', outside);
  write('fan', status.fan ? 'Вентилятор включён' : 'Вентилятор выключен');
  write('fan-reason', fanReason(status));
  const card = byId('fan-card');
  const fault = status.fanOk === 0 && Boolean(status.currentValid);
  card.classList.toggle('running', Boolean(status.fan) && !fault);
  card.classList.toggle('fault', fault);
  card.querySelector('.fan-warning').hidden = !fault;
  write('active-mode', modes[status.mode] ?? 'Неизвестный режим');
  write('dryness', !inside[5] || !outside[5] ? 'Ожидание показаний влажности' :
    outside[2] < inside[2] ? 'На улице суше' :
    outside[2] > inside[2] ? 'На улице влажнее' : 'Абс. влажность одинаковая');
  write('firmware', 'v' + status.firmware);
  write('flash', status.flashBytes ? number.format(status.flashBytes / 1048576) + ' Мб' : 'Недоступна');
  write('uptime', uptime(status.uptimeSeconds));
  const runtime = status.runtime;
  for (const name of ['unit', 'motor', 'heat']) {
    write('runtime-' + name, runtime ? number.format(runtime[name]) + ' ч' : '—');
  }
  write('runtime-source', runtime ? (['Нет копии', 'Flash', 'BKP с учётом Flash'][runtime.source] ?? '—') : '—');
  write('runtime-backup', runtime ? (runtime.backupValid ? 'Действительна' : 'Нет действительной копии') : '—');
  write('runtime-flash', runtime ? (runtime.flashFailed ? 'Ошибка записи' :
    runtime.flashValid ? 'Действительна' : 'Нет действительной копии') : '—');
  write('ip', status.ip);
  write('actual-gateway', status.gateway);
  write('mac', status.mac);
  write('ethernet', status.link ? 'Подключено' : 'Нет соединения');
  write('address-mode', status.dhcpActive ? 'DHCP' : status.dhcpEnabled ? 'Резервный статический' : 'Статический');
  write('clock', status.clockValid ? [status.hour, status.minute].map(n => String(n).padStart(2, '0')).join(':')
    : status.rtcReadable === 0 ? 'RTC недоступен' : 'Время не установлено');
  write('errors', `${inside[4]} / ${outside[4]}`);
  const currentValid = status.currentValid === undefined || Boolean(status.currentValid);
  write('fan-health', currentValid ? (status.fanOk ? 'Ошибок нет' : 'Ошибка теста') : 'Ток недостоверен');
  write('current', `${currentValid ? status.current + ' мА' : '—'} / ${number.format(status.offset / 10)} мВ`);
}

function canvasSurface(id) {
  const canvas = byId(id);
  const width = canvas.clientWidth;
  const height = canvas.clientHeight;
  if (!width || !height) return null;
  const ratio = window.devicePixelRatio || 1;
  canvas.width = Math.round(width * ratio);
  canvas.height = Math.round(height * ratio);
  const ctx = canvas.getContext('2d');
  ctx.setTransform(ratio, 0, 0, ratio, 0, 0);
  return { ctx, width, height, left: 44, right: width - 18 };
}

function eventState(point, kind) {
  const validity = point[5];
  if (!(validity & 4)) return null;
  if (kind === 'fan') return Boolean(point[4]);
  return (validity & 3) === 3 ? point[3] < point[2] : null;
}

function plotSeries(points, column, validMask) {
  return points.map(point => point[5] & validMask ? point[column] / 100 : null);
}

function ageLabel(seconds) {
  if (!seconds) return '0';
  return seconds % 3600 === 0 ? `−${seconds / 3600} ч` : `−${Math.round(seconds / 60)} мин`;
}

function drawGraph(id, column, colors) {
  const surface = canvasSurface(id);
  if (!surface) return;
  const { ctx, width, height, left, right } = surface;
  const points = history?.points ?? [];
  const series = [plotSeries(points, column, 1), plotSeries(points, column + 1, 2)];
  const values = series.flat().filter(value => value !== null);
  const min = values.length ? Math.floor(Math.min(...values) - .1) : 0;
  const max = values.length ? Math.max(min + 1, Math.ceil(Math.max(...values) + .1)) : 1;
  const top = 11;
  const bottom = height - 23;
  const span = right - left;
  const y = value => bottom - (value - min) / (max - min) * (bottom - top);
  ctx.font = '12px system-ui, sans-serif';
  ctx.fillStyle = colors.getPropertyValue('--muted');
  ctx.strokeStyle = colors.getPropertyValue('--chart-grid');
  ctx.beginPath();
  for (let tick = 0; tick <= 4; tick++) {
    const value = min + (max - min) * tick / 4;
    ctx.textAlign = 'right';
    ctx.fillText(number.format(value), left - 6, y(value) + 4);
    ctx.moveTo(left, y(value));
    ctx.lineTo(right, y(value));
  }
  const ticks = width < 525 ? 5 : 10;
  for (let tick = 0; tick <= ticks; tick++) {
    const x = left + span * tick / ticks;
    ctx.moveTo(x, top);
    ctx.lineTo(x, bottom);
    ctx.textAlign = 'center';
    if (history) ctx.fillText(ageLabel(points.length * history.stepSeconds * (ticks - tick) / ticks), x, height - 5);
  }
  ctx.stroke();
  if (!values.length) {
    ctx.textAlign = 'center';
    ctx.fillText(history ? 'Пока нет замеров' : 'Ожидание истории', (left + right) / 2, height / 2);
    return;
  }
  series.forEach((values, i) => {
    ctx.strokeStyle = ctx.fillStyle = colors.getPropertyValue(i ? '--orange' : '--blue');
    ctx.lineWidth = 2.2;
    ctx.beginPath();
    values.forEach((value, index) => {
      if (value === null) return;
      const x = left + span * (index + 1) / points.length;
      if (index && values[index - 1] !== null) ctx.lineTo(x, y(value));
      else ctx.moveTo(x, y(value));
      if ((index === 0 || values[index - 1] === null) &&
          (index === points.length - 1 || values[index + 1] === null)) {
        ctx.fillRect(x - 2, y(value) - 2, 4, 4);
      }
    });
    ctx.stroke();
  });
}

function drawTrack(kind, colors) {
  const surface = canvasSurface(kind + '-track');
  if (!surface) return;
  const { ctx, height, left, right } = surface;
  const points = history?.points ?? [];
  const size = (right - left) / points.length;
  const active = colors.getPropertyValue(kind === 'dry' ? '--track-dry' : '--track-fan');
  const inactive = colors.getPropertyValue('--track-off');
  ctx.fillStyle = colors.getPropertyValue('--track-empty');
  ctx.fillRect(left, 1, right - left, height - 2);
  points.forEach((point, index) => {
    const state = eventState(point, kind);
    if (state === null) return;
    ctx.fillStyle = state ? active : inactive;
    const start = Math.round(left + index * size);
    const end = Math.round(left + (index + 1) * size);
    ctx.fillRect(start, 1, end - start, height - 2);
  });
}

function drawHistory() {
  const colors = getComputedStyle(document.documentElement);
  drawGraph('temperature', 0, colors);
  drawGraph('humidity', 2, colors);
  drawTrack('dry', colors);
  drawTrack('fan', colors);
}

function settingsMessage(message, error = false) {
  write('settings-message', message);
  byId('settings-message').classList.toggle('error', error);
}

function checkedValue(name, config) {
  const enabled = Boolean(config.flags & (1 << flags[name]));
  return name === 'TFT_OFF' ? !enabled : enabled;
}

function showThresholds() {
  const mode = Number(input('mode').value);
  const thresholds = saved?.thresholds?.[mode];
  write('mode-temp', mode >= 2 && thresholds ? fixed(thresholds[0], '°C') : '—');
  write('mode-delta', mode >= 2 && thresholds ? fixed(thresholds[1], mode === 2 ? '°C' : 'г/м³') : '—');
}

function fillSettings(config) {
  saved = config;
  fields.forEach(name => {
    input(name).value = name === 'timezone' ? Number((config.timezone / 60).toFixed(6)) : config[name];
  });
  Object.keys(flags).forEach(name => { input(name).checked = checkedValue(name, config); });
  showThresholds();
  editing = false;
}

function loadSettings() {
  if (saving || editing || settingsJob) return settingsJob;
  const fieldset = byId('settings-fields');
  fieldset.disabled = true;
  settingsMessage('Чтение настроек…');
  settingsJob = request('settings').then(config => {
    fillSettings(config);
    fieldset.disabled = false;
    settingsMessage(config.saveFailed ? 'Ошибка записи во Flash. Устройство повторяет сохранение.' :
      config.pending ? 'Устройство сохраняет настройки…' : '', Boolean(config.saveFailed));
  }).catch(error => settingsMessage('Не удалось прочитать настройки. ' + error.message, true))
    .finally(() => { settingsJob = null; });
  return settingsJob;
}

function validIp(value) {
  const parts = value.split('.');
  return parts.length === 4 && parts.every(part => /^(0|[1-9]\d{0,2})$/.test(part) && Number(part) <= 255);
}

function validNtpServer(value) {
  if (value.length < 1 || value.length > 63) return false;
  if (validIp(value)) return true;
  return value.split('.').every(label => label.length >= 1 && label.length <= 63 &&
    /^[A-Za-z0-9](?:[A-Za-z0-9-]*[A-Za-z0-9])?$/.test(label));
}

async function saveSettings(event) {
  event.preventDefault();
  if (saving) return;
  for (const name of ipFields) {
    const field = input(name);
    field.value = field.value.trim();
    if (!validIp(field.value)) {
      field.setCustomValidity('Введите четыре числа от 0 до 255 через точку.');
      field.reportValidity();
      return;
    }
  }
  const ntpServer = input('ntpServer');
  ntpServer.value = ntpServer.value.trim();
  if (!validNtpServer(ntpServer.value)) {
    ntpServer.setCustomValidity('Введите IPv4-адрес или DNS-имя длиной до 63 символов.');
    ntpServer.reportValidity();
    return;
  }
  const parameters = new URLSearchParams({ send: 'Apply' });
  fields.forEach(name => {
    const value = input(name).value;
    if (name === 'timezone') {
      parameters.set(name, String(Math.round(Number(value) * 60)));
    } else {
      parameters.set(name, name === 'ntpServer' || ipFields.includes(name) ? value : String(Number(value)));
    }
  });
  const toggles = Object.entries(flags).filter(([name]) => name === 'TFT_OFF' ? !input(name).checked : input(name).checked);
  toggles.forEach(([name]) => parameters.set(name, 'on'));
  const expectedFlags = toggles.reduce((bits, [, bit]) => bits | (1 << bit), 0);
  const flagMask = Object.values(flags).reduce((bits, bit) => bits | (1 << bit), 0);
  const fieldset = byId('settings-fields');
  saving = fieldset.disabled = true;
  settingsMessage('Сохранение настроек…');
  let accepted = false;
  let flashFailed = false;
  try {
    await request('settings', { method: 'POST', headers: { 'Content-Type': 'application/vnd.podval.settings' }, body: parameters.toString() });
    accepted = true;
    const deadline = Date.now() + 12000;
    while (Date.now() < deadline) {
      await new Promise(resolve => setTimeout(resolve, 750));
      const config = await request('settings');
      flashFailed = Boolean(config.saveFailed);
      if (flashFailed) settingsMessage('Ошибка записи во Flash. Устройство повторяет сохранение.', true);
      else settingsMessage('Сохранение настроек…');
      if (!config.pending && !flashFailed && (config.flags & flagMask) === expectedFlags &&
          fields.every(name => String(config[name]) === parameters.get(name))) {
        fillSettings(config);
        settingsMessage('Настройки сохранены.');
        return;
      }
    }
    throw new Error(flashFailed ? 'Запись во Flash не завершилась. Устройство продолжит попытки.' : 'Время ожидания истекло.');
  } catch (error) {
    settingsMessage((accepted ? 'Сохранение не подтверждено. ' : 'Запрос не подтверждён. ') + error.message, true);
  } finally {
    saving = fieldset.disabled = false;
  }
}

function refresh(includeHistory = true) {
  if (refreshJob || saving) return refreshJob;
  const button = byId('refresh');
  button.disabled = true;
  refreshJob = (async () => {
    try {
      latestStatus = await request('status');
      showStatus(latestStatus);
      write('connection', 'Осушитель 2.5 на связи');
      byId('connection').classList.remove('error');
    } catch (error) {
      write('connection', 'Нет связи с API. Показания могли устареть.');
      byId('fan-card').classList.remove('running');
      byId('connection').classList.add('error');
    }
    if (!includeHistory || byId('home').hidden) return;
    try {
      history = await request('history');
      const interval = Math.round(history.stepSeconds / 60);
      write('history-note', interval ?
        `Шаг ${interval} мин. Шкала относительно последнего замера. Светлые участки полос — нет данных.` :
        `Шаг ${history.stepSeconds} с. Шкала относительно последнего замера.`);
      drawHistory();
    } catch (error) {
      write('history-note', history ? 'Не удалось обновить историю.' : 'История недоступна.');
    }
  })().finally(() => {
    refreshJob = null;
    button.disabled = false;
  });
  return refreshJob;
}

async function updateDiagnosticLog(action = 'refresh') {
  const update = byId('diag-refresh');
  const erase = byId('diag-clear');
  const save = byId('diag-save');
  if (update.disabled) return;
  const log = byId('diag-log');
  update.disabled = erase.disabled = save.disabled = true;
  write('diag-status', action === 'clear' ? 'Очистка…' : 'Загрузка…');
  try {
    if (action === 'clear') {
      await request('diag/clear', {
        method: 'POST', headers: { 'Content-Type': 'application/vnd.podval.diag-clear' }
      });
      log.textContent = 'Журнал пуст.';
    }
    const text = await request('diag', undefined, 'text');
    if (action === 'save') {
      const link = document.createElement('a');
      const url = URL.createObjectURL(new Blob([text], { type: 'text/plain;charset=utf-8' }));
      link.href = url;
      link.download = 'log.txt';
      link.click();
      setTimeout(() => URL.revokeObjectURL(url), 1000);
    } else {
      log.textContent = text || 'Журнал пуст.';
      log.scrollTop = log.scrollHeight;
    }
    write('diag-status', '');
  } catch {
    write('diag-status', 'Не удалось выполнить операцию с журналом.');
  } finally {
    update.disabled = erase.disabled = save.disabled = false;
  }
}

function showTab() {
  const requested = location.hash.slice(1);
  const tabs = ['home', 'settings', 'info'];
  const tab = tabs.includes(requested) ? requested : 'home';
  closeDiagnosticHelp();
  tabs.forEach(id => {
    byId(id).hidden = id !== tab;
    const link = document.querySelector(`nav a[href="#${id}"]`);
    if (id === tab) link.setAttribute('aria-current', 'page');
    else link.removeAttribute('aria-current');
  });
  if (tab === 'settings') loadSettings();
  if (tab === 'home') drawHistory();
  if (tab === 'info') updateDiagnosticLog();
  refresh();
}

let activeDiagnosticHelp;

function closeDiagnosticHelp() {
  if (!activeDiagnosticHelp) return;
  activeDiagnosticHelp.panel.hidden = true;
  activeDiagnosticHelp.button.setAttribute('aria-expanded', 'false');
  activeDiagnosticHelp = undefined;
}

document.querySelectorAll('.diagnostic-help-button').forEach(button => {
  const row = button.closest('.diagnostic-row');
  const panel = byId(button.getAttribute('aria-controls'));

  function open(pinned) {
    closeDiagnosticHelp();
    button.parentElement.append(panel);
    panel.hidden = false;
    button.setAttribute('aria-expanded', 'true');
    activeDiagnosticHelp = { button, panel, row, pinned };
  }

  button.addEventListener('pointerenter', event => {
    if (event.pointerType === 'mouse' && activeDiagnosticHelp?.button !== button) open(false);
  });
  row.addEventListener('pointerleave', () => {
    if (activeDiagnosticHelp?.button === button && !activeDiagnosticHelp.pinned) closeDiagnosticHelp();
  });
  button.addEventListener('click', () => {
    if (activeDiagnosticHelp?.button === button && activeDiagnosticHelp.pinned) closeDiagnosticHelp();
    else open(true);
  });
});
document.addEventListener('pointerdown', event => {
  if (activeDiagnosticHelp && !activeDiagnosticHelp.row.contains(event.target)) closeDiagnosticHelp();
});
document.addEventListener('keydown', event => {
  if (event.key === 'Escape') closeDiagnosticHelp();
});

const colorScheme = byId('color-scheme');
const quickScheme = colorScheme.cloneNode(true);
quickScheme.id = 'quick-scheme';
quickScheme.setAttribute('aria-label', 'Цветовая схема');
document.querySelector('.topbar-inner').append(quickScheme);
quickScheme.value = colorScheme.value = document.documentElement.dataset.palette ?? 'light';
function changeScheme(event) {
  const scheme = event.target.value;
  quickScheme.value = colorScheme.value = scheme;
  document.documentElement.dataset.palette = scheme;
  try { localStorage.setItem(colorSchemeKey, scheme); } catch {}
  drawHistory();
}
colorScheme.addEventListener('change', changeScheme);
quickScheme.addEventListener('change', changeScheme);

modes.forEach((name, value) => input('mode').add(new Option(name, value)));
form.addEventListener('submit', saveSettings);
form.addEventListener('input', event => {
  if (event.target === colorScheme) return;
  event.target.setCustomValidity('');
  editing = true;
  settingsMessage('');
  showThresholds();
});
form.addEventListener('invalid', event => {
  const details = event.target.closest('details');
  if (details) details.open = true;
}, true);
byId('cancel-settings').addEventListener('click', () => {
  if (saved) {
    [...ipFields, 'ntpServer'].forEach(name => input(name).setCustomValidity(''));
    fillSettings(saved);
  }
  settingsMessage('');
});
byId('refresh').addEventListener('click', () => {
  if (!byId('settings').hidden) loadSettings();
  refresh();
});
window.addEventListener('hashchange', showTab);
byId('diag-refresh').onclick = () => updateDiagnosticLog();
byId('diag-clear').onclick = () => updateDiagnosticLog('clear');
byId('diag-save').onclick = () => updateDiagnosticLog('save');
byId('fan-test').addEventListener('click', async () => {
  const button = byId('fan-test');
  if (button.disabled) return;
  button.disabled = true;
  write('fan-test-status', 'Проверка вентилятора…');
  try {
    await request('fan-test', {
      method: 'POST',
      headers: { 'Content-Type': 'application/vnd.podval.settings' },
      body: ''
    });
    const deadline = Date.now() + 12000;
    while (Date.now() < deadline) {
      await new Promise(resolve => setTimeout(resolve, 750));
      const result = await request('fan-test').catch(() => null);
      if (!result || result.status === 1 || result.status === 2) continue;
      const current = number.format(result.current) + ' мА';
      const messages = {
        3: `Ток в норме · ${current}`,
        4: `Ток вне допустимого диапазона · ${current}`,
        5: 'Не удалось измерить ток.',
        6: 'Тест отменён.'
      };
      write('fan-test-status', messages[result.status] || 'Результат теста недоступен.');
      return;
    }
    write('fan-test-status', 'Контроллер не подтвердил результат теста.');
  } catch {
    write('fan-test-status', 'Не удалось запустить тест вентилятора.');
  } finally {
    button.disabled = false;
  }
});
byId('current-calibration').addEventListener('click', async () => {
  const button = byId('current-calibration');
  const endpoint = 'current-calibration';
  const statusId = 'current-calibration-status';
  if (button.disabled) return;
  button.disabled = true;
  write(statusId, 'Калибровка ACS758…');
  try {
    await request(endpoint, {
      method: 'POST',
      headers: { 'Content-Type': 'application/vnd.podval.settings' },
      body: ''
    });
    const deadline = Date.now() + 12000;
    while (Date.now() < deadline) {
      await new Promise(resolve => setTimeout(resolve, 750));
      const result = await request(endpoint).catch(() => null);
      if (!result || result.status === 1) continue;
      const messages = {
        2: `Калибровка завершена. Нулевое смещение: ${number.format(result.offset / 10)} мВ.`,
        3: 'Калибровка доступна при выключенном реле и после завершения самотеста.',
        4: 'Для калибровки включите автоматическое смещение ACS758 в настройках.',
        5: 'Не удалось получить достоверное нулевое смещение ACS758.'
      };
      write(statusId, messages[result.status] || 'Результат калибровки недоступен.');
      if (result.status === 2) refresh(false);
      return;
    }
    write(statusId, 'Контроллер не подтвердил результат калибровки.');
  } catch {
    write(statusId, 'Не удалось запустить калибровку ACS758.');
  } finally {
    button.disabled = false;
  }
});
byId('reboot').addEventListener('click', async () => {
  const button = byId('reboot');
  if (button.disabled) return;
  button.disabled = true;
  write('reboot-status', 'Перезапуск…');
  try {
    await request('reboot', {
      method: 'POST',
      headers: { 'Content-Type': 'application/vnd.podval.settings' },
      body: ''
    });
    write('reboot-status', 'Команда принята. Ожидание сохранения наработки и перезапуска…');
    const deadline = Date.now() + 15000;
    while (Date.now() < deadline) {
      await new Promise(resolve => setTimeout(resolve, 750));
      const state = await request('settings').catch(() => null);
      if (!state || state.rebootPending) continue;
      if (state.rebootFailed) {
        write('reboot-status', 'Перезапуск отменён из-за ошибки записи во Flash. Повторите команду.');
      } else if (state.rebootPending !== undefined) {
        write('reboot-status', 'Контроллер снова доступен.');
      } else {
        write('reboot-status', 'Команда перезапуска принята.');
      }
      return;
    }
    write('reboot-status', 'Команда принята. Перезапуск пока не подтверждён.');
  } catch {
    write('reboot-status', 'Команда перезапуска не подтверждена.');
  } finally {
    button.disabled = false;
  }
});
new ResizeObserver(drawHistory).observe(byId('home'));
setInterval(() => {
  if (!latestStatus || latestStatus.autoUpdate) refresh();
}, 60000);
showTab();
