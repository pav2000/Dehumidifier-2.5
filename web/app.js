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
let networkTestRunning = false;
let requestQueue = Promise.resolve();

function request(path, options, responseType = 'json') {
  // Обычные запросы идут по очереди, чтобы сохранять порядок действий интерфейса.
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
    case 12: return 'Ручное проветривание по таймеру';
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

function showCondensation(sample) {
  const surface = byId('surface-temperature').valueAsNumber;
  const dew = sample?.[5] && !sample[3] ? dewPoint(sample[0], sample[1]) : null;
  if (!Number.isFinite(surface) || dew === null) {
    write('condensation-result', 'Нужны температура поверхности и достоверные показания датчика подвала.');
    return;
  }
  const margin = surface - dew;
  const result = margin <= 0 ? 'Возможен конденсат' : margin < 2 ? 'Малый запас до конденсации' : 'Поверхность теплее точки росы';
  write('condensation-result', result + ' · запас ' + number.format(margin) + ' °C');
}


function uptime(seconds) {
  const days = Math.floor(seconds / 86400);
  const hours = Math.floor(seconds / 3600) % 24;
  const minutes = Math.floor(seconds / 60) % 60;
  return [days && `${days} д`, hours && `${hours} ч`, `${minutes} мин`].filter(Boolean).join(' ');
}

const motorCurrent = { count: 0, mean: 0, min: Infinity, max: -Infinity };

function showStatus(status) {
  const { inside, outside } = status;
  showSensor('inside', inside);
  showSensor('outside', outside);
  showCondensation(inside);
  showVentilationTimer(status);
  write('fan', status.fan ? 'Вентилятор включён' : 'Вентилятор выключен');
  write('fan-reason', fanReason(status));
  const card = byId('fan-card');
  const fault = status.fanOk === 0 && Boolean(status.currentValid);
  card.classList.toggle('running', Boolean(status.fan) && !fault);
  card.classList.toggle('fault', fault);
  card.querySelector('.fan-warning').hidden = !fault;
  write('active-mode', modes[status.mode] ?? 'Неизвестный режим');
  write('dryness', !inside[5] || !outside[5] ? 'Ожидание показаний влажности' :
    outside[2] < inside[2] ? 'На улице суше на ' + number.format((inside[2] - outside[2]) / 100) + ' г/м³' :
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
  write('hero-current', currentValid && Number.isFinite(status.current)
    ? 'Ток двигателя ' + number.format(status.current / 1000) + ' А' : '');
  card.classList.toggle('testing', status.fanReason === 10 && !fault);
  if (status.fan && currentValid && Number.isFinite(status.current) && status.fanReason !== 10) {
    motorCurrent.count++;
    motorCurrent.mean += (status.current - motorCurrent.mean) / motorCurrent.count;
    motorCurrent.min = Math.min(motorCurrent.min, status.current);
    motorCurrent.max = Math.max(motorCurrent.max, status.current);
  }
  write('motor-current-summary', motorCurrent.count
    ? [motorCurrent.min, motorCurrent.mean, motorCurrent.max].map(value => Math.round(value)).join(' / ') +
      ' мА · замеров: ' + motorCurrent.count : 'Ожидание замеров при работающем двигателе');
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


let selectedHistoryIndex = null;

function drawGraph(id, column, colors) {
  const surface = canvasSurface(id);
  if (!surface) return;
  const { ctx, width, height, left, right } = surface;
  const points = visibleHistory();
  const series = [plotSeries(points, column, 1), plotSeries(points, column + 1, 2)];
  const values = series.flat().filter(value => value !== null);
  const min = values.length ? Math.floor(Math.min(...values) - .1) : 0;
  const max = values.length ? Math.max(min + 1, Math.ceil(Math.max(...values) + .1)) : 1;
  const top = 11;
  const bottom = height - 23;
  const span = right - left;
  ctx.fillStyle = colors.getPropertyValue('--fan-band');
  points.forEach((point, index) => {
    if (eventState(point, 'fan') !== true) return;
    const start = Math.round(left + span * index / points.length);
    const end = Math.round(left + span * (index + 1) / points.length);
    ctx.fillRect(start, top, end - start, bottom - top);
  });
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
  if (selectedHistoryIndex !== null && selectedHistoryIndex < points.length) {
    const x = left + span * (selectedHistoryIndex + 1) / points.length;
    ctx.strokeStyle = colors.getPropertyValue('--muted');
    ctx.lineWidth = 1;
    ctx.beginPath();
    ctx.moveTo(x, top);
    ctx.lineTo(x, bottom);
    ctx.stroke();
  }
}

function drawTrack(kind, colors) {
  const surface = canvasSurface(kind + '-track');
  if (!surface) return;
  const { ctx, height, left, right } = surface;
  const points = visibleHistory();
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
  showHistorySummary();
  showDryingEstimates();
  drawHistoryAnalysis(colors);

}

function selectHistorySample(index) {
  const points = visibleHistory();
  if (!points.length) return;
  selectedHistoryIndex = Math.max(0, Math.min(points.length - 1, index));
  const point = points[selectedHistoryIndex];
  const value = (column, unit) => point[5] & (1 << (column % 2)) ? fixed(point[column], unit) : '—';
  const fan = eventState(point, 'fan');
  const output = byId('history-sample');
  output.hidden = false;
  output.textContent = [
    ageLabel((points.length - 1 - selectedHistoryIndex) * history.stepSeconds),
    `Подвал ${value(0, '°C')} / ${value(2, 'г/м³')}`,
    `Улица ${value(1, '°C')} / ${value(3, 'г/м³')}`,
    'Вентилятор: ' + (fan === null ? 'нет данных' : fan ? 'включён' : 'выключен')
  ].join(' · ');
  drawHistory();
}

for (const id of ['temperature', 'humidity']) {
  const canvas = byId(id);
  const selectAtPointer = event => {
    const rect = canvas.getBoundingClientRect();
    const relative = (event.clientX - rect.left - 44) / (rect.width - 62);
    selectHistorySample(Math.floor(relative * visibleHistory().length));
  };
  canvas.addEventListener('pointermove', event => {
    if (event.pointerType === 'mouse') selectAtPointer(event);
  });
  canvas.addEventListener('pointerdown', selectAtPointer);
  canvas.addEventListener('keydown', event => {
    if (event.key !== 'ArrowLeft' && event.key !== 'ArrowRight') return;
    event.preventDefault();
    selectHistorySample((selectedHistoryIndex ?? visibleHistory().length) + (event.key === 'ArrowLeft' ? -1 : 1));
  });
}
let analysisRange = null;
let analysisDragStart = null;

function drawHistoryAnalysis(colors) {
  if (byId('history').hidden) return;
  const points = visibleHistory();
  const surface = canvasSurface('humidity-gap');
  if (!surface) return;
  const {ctx, left, right, height} = surface;
  const top = 14, bottom = height - 23;
  const step = history?.stepSeconds ?? 0;
  const x = index => left + (right - left) * index / points.length;
  const last = Math.max(0, points.length - 1);
  let [start, end] = analysisRange ?? [0, last];
  start = Math.min(start, last);
  end = Math.min(end, last);
  byId('history-from').max = byId('history-to').max = last;
  byId('history-from').value = start;
  byId('history-to').value = end;
  const slice = points.slice(start, end + 1);
  const known = slice.filter(point => eventState(point, 'fan') !== null);
  const readings = slice.filter(point => point[5] & 1);
  const first = readings[0], final = readings.at(-1);
  write('history-selection-title', points.length
    ? 'Сводка · ' + ageLabel((last - start) * step) + ' … ' + ageLabel((last - end) * step)
    : 'Сводка по интервалу');
  write('history-range-humidity', first
    ? [first[2], final[2]].map(value => number.format(value / 100)).join(' → ') + ' г/м³' : '—');
  write('history-range-change', first && readings.length > 1 ? fixed(final[2] - first[2], 'г/м³') : '—');
  write('history-range-fan', known.length
    ? known.filter(point => point[4]).length + ' из ' + known.length + ' известных' : '—');
  byId('history-range-export').disabled = !slice.some(point => point[5] & 4);
  if (!points.length) return;
  const gaps = points.map(point => (point[5] & 3) === 3 ? (point[2] - point[3]) / 100 : null);
  const values = gaps.filter(value => value !== null);
  const mode = latestStatus?.mode;
  const threshold = mode >= 3 && saved?.thresholds?.[mode] ? saved.thresholds[mode][1] / 100 : null;
  const min = Math.min(-.2, ...values), max = Math.max(.2, threshold ?? 0, ...values);
  const y = value => bottom - (value - min) * (bottom - top) / (max - min);
  if (analysisRange) {
    ctx.fillStyle = colors.getPropertyValue('--chart-grid');
    ctx.globalAlpha = .5;
    ctx.fillRect(x(start), top, x(end + 1) - x(start), bottom - top);
    ctx.globalAlpha = 1;
  }
  ctx.fillStyle = colors.getPropertyValue('--fan-band');
  points.forEach((point, i) => {
    if (eventState(point, 'fan') === true) ctx.fillRect(x(i), top, x(i + 1) - x(i), bottom - top);
  });
  const horizontal = (value, color, dash = []) => {
    ctx.strokeStyle = ctx.fillStyle = color;
    ctx.setLineDash(dash);
    ctx.beginPath();
    ctx.moveTo(left, y(value));
    ctx.lineTo(right, y(value));
    ctx.stroke();
    ctx.fillText(number.format(value), left - 6, y(value) + 4);
    ctx.setLineDash([]);
  };
  ctx.font = '12px system-ui';
  ctx.textAlign = 'right';
  horizontal(0, colors.getPropertyValue('--muted'));
  if (threshold !== null) horizontal(threshold, colors.getPropertyValue('--orange'), [5, 4]);
  ctx.strokeStyle = colors.getPropertyValue('--blue');
  ctx.lineWidth = 2;
  ctx.beginPath();
  gaps.forEach((gap, i) => {
    if (gap === null) return;
    if (i && gaps[i - 1] !== null) ctx.lineTo(x(i + 1), y(gap));
    else ctx.moveTo(x(i + 1), y(gap));
  });
  ctx.stroke();
  points.forEach((point, i) => {
    if (i === 0 || gaps[i] === null) return;
    const fan = eventState(point, 'fan'), prior = eventState(points[i - 1], 'fan');
    if (fan === null || prior === null || fan === prior) return;
    ctx.fillStyle = colors.getPropertyValue(fan ? '--blue' : '--orange');
    ctx.beginPath();
    ctx.arc(x(i + 1), y(gaps[i]), 4, 0, Math.PI * 2);
    ctx.fill();
  });
  ctx.fillStyle = colors.getPropertyValue('--muted');
  ctx.textAlign = 'center';
  for (let tick = 0; tick <= 4; tick++) {
    ctx.fillText(ageLabel(points.length * step * (4 - tick) / 4), x(points.length * tick / 4), height - 5);
  }
  if (!values.length) ctx.fillText('Нет достоверных пар замеров', (left + right) / 2, height / 2);
}

function analysisPointerIndex(event) {
  const rect = event.currentTarget.getBoundingClientRect();
  const count = visibleHistory().length;
  return Math.max(0, Math.min(count - 1, Math.round((event.clientX - rect.left - 44) / (rect.width - 62) * count) - 1));
}
const analysisChart = byId('humidity-gap');
analysisChart.addEventListener('pointerdown', event => {
  analysisDragStart = analysisPointerIndex(event);
  analysisChart.setPointerCapture(event.pointerId);
});
analysisChart.addEventListener('pointermove', event => {
  if (analysisDragStart === null) return;
  const index = analysisPointerIndex(event);
  if (index === analysisDragStart && !analysisRange) return;
  analysisRange = [Math.min(index, analysisDragStart), Math.max(index, analysisDragStart)];
  drawHistory();
});
analysisChart.addEventListener('pointerup', event => {
  const index = analysisPointerIndex(event);
  if (index === analysisDragStart && visibleHistory().length) {
    selectHistorySample(index);
    const points = visibleHistory();
    const previous = index ? eventState(points[index - 1], 'fan') : null;
    const current = eventState(points[index], 'fan');
    const transition = previous !== null && current !== null && previous !== current
      ? (current ? 'Включение · ' : 'Остановка · ') : '';
    write('history-gap-sample', transition + byId('history-sample').textContent);
  }
  analysisDragStart = null;
});
analysisChart.addEventListener('pointercancel', () => { analysisDragStart = null; });
for (const id of ['history-from', 'history-to']) {
  byId(id).addEventListener('input', () => {
    const start = Number(byId('history-from').value), end = Number(byId('history-to').value);
    analysisRange = [Math.min(start, end), Math.max(start, end)];
    drawHistory();
  });
}
byId('history-reset-range').addEventListener('click', () => {
  analysisRange = null;
  write('history-gap-sample', '');
  drawHistory();
});
byId('history-range-export').addEventListener('click', () => {
  const points = visibleHistory();
  const [start, end] = analysisRange ?? [0, points.length - 1];
  exportHistory(points.slice(start, end + 1), history.points.length - points.length + start);
});
function visibleHistory() {
  const points = history?.points ?? [];
  const hours = byId('history').hidden ? 2 : Number(byId('history-period').value);
  return hours && history?.stepSeconds > 0
    ? points.slice(-Math.max(1, Math.floor(hours * 3600 / history.stepSeconds)))
    : points;
}

function showDryingEstimates() {
  if (byId('history').hidden) return;
  const points = visibleHistory();
  const step = history?.stepSeconds ?? 0;
  const airflow = byId('airflow-rate').valueAsNumber;
  const target = byId('humidity-target').valueAsNumber;
  let moisture = 0;
  let intervals = 0;
  for (const point of points) {
    if (eventState(point, 'fan') !== true || (point[5] & 3) !== 3) continue;
    moisture += (point[2] - point[3]) / 100;
    intervals++;
  }
  write('water-estimate', !(airflow > 0) ? 'Укажите фактический расход воздуха.' :
    intervals && step > 0
      ? 'Чистый вынос влаги по известным интервалам: около ' +
        number.format(moisture * airflow * step / 3600000) + ' л'
      : 'Нет достоверных замеров при работающем вентиляторе.');

  const first = points.findIndex(point => point[5] & 1);
  const last = points.length - 1;
  const current = points[last]?.[5] & 1 ? points[last][2] / 100 : null;
  let forecast = 'Недостаточно данных для оценки тренда.';
  if (!(target > 0)) forecast = 'Укажите целевую абсолютную влажность.';
  else if (current !== null && current <= target) forecast = 'По последнему замеру цель достигнута.';
  else if (current !== null && first >= 0 && step * (last - first) >= 1800) {
    const rate = (points[first][2] / 100 - current) / ((last - first) * step / 3600);
    forecast = rate > 0 ? 'При сохранении среднего темпа: около ' +
      number.format((current - target) / rate) + ' ч' : 'За выбранный период влажность не снизилась.';
  }
  write('drying-forecast', forecast);
}

byId('airflow-rate').addEventListener('input', showDryingEstimates);
byId('humidity-target').addEventListener('input', showDryingEstimates);
function showVentilationTimer(status) {
  const available = Number.isFinite(status?.ventilationSeconds);
  byId('timer-controls').hidden = !available;
  if (!available) return;
  const seconds = status.ventilationSeconds;
  byId('timer-cancel').hidden = seconds === 0;
  write('timer-status', seconds ? 'Осталось ' + Math.ceil(seconds / 60) + ' мин' : '');
}

async function changeVentilationTimer(duration) {
  const start = byId('timer-start');
  const cancel = byId('timer-cancel');
  start.disabled = cancel.disabled = true;
  try {
    await request('ventilation/' + duration, {
      method: 'POST', headers: {'Content-Type': 'application/vnd.podval.settings'}, body: ''
    }, 'text');
    const targetSeconds = duration === 'cancel' ? 0 : Number(duration) * 60;
    for (let attempt = 0; attempt < 8; attempt++) {
      await new Promise(resolve => setTimeout(resolve, 350));
      if (refreshJob) await refreshJob;
      const status = await refresh(false);
      const remaining = status?.ventilationSeconds;
      if (targetSeconds === 0 ? remaining === 0 :
          remaining <= targetSeconds && remaining >= targetSeconds - 5) return;
    }
    write('timer-status', 'Контроллер не подтвердил действие. Проверьте режим и датчики.');
  } catch {
    write('timer-status', 'Не удалось отправить команду таймера.');
  } finally {
    start.disabled = cancel.disabled = false;
  }
}

byId('timer-start').addEventListener('click', () => changeVentilationTimer(byId('timer-duration').value));
byId('timer-cancel').addEventListener('click', () => changeVentilationTimer('cancel'));
byId('surface-temperature').addEventListener('input', () => showCondensation(latestStatus?.inside));
const historyFullscreen = byId('history-fullscreen');
const fullscreenCharts = byId('history-content');
function closeExpandedCharts() {
  fullscreenCharts.classList.remove('charts-expanded');
  document.body.classList.remove('charts-modal-open');
  byId('history-close-fullscreen').hidden = true;
  historyFullscreen.focus();
}
historyFullscreen.addEventListener('click', () => {
  fullscreenCharts.classList.add('charts-expanded');
  document.body.classList.add('charts-modal-open');
  const close = byId('history-close-fullscreen');
  close.hidden = false;
  close.focus();
});
byId('history-close-fullscreen').addEventListener('click', closeExpandedCharts);
document.addEventListener('keydown', event => {
  if (event.key === 'Escape' && fullscreenCharts.classList.contains('charts-expanded')) closeExpandedCharts();
});
byId('history-period').addEventListener('change', () => {
  analysisRange = null;
  write('history-gap-sample', '');
  selectedHistoryIndex = null;
  byId('history-sample').hidden = true;
  drawHistory();
});
function showHistorySummary() {
  const count = history?.stepSeconds > 0 ? Math.floor(86400 / history.stepSeconds) : 0;
  const points = count ? history.points.slice(-count) : [];
  byId('history-export').disabled = !history?.points.length;
  let observed = 0;
  let active = 0;
  let starts = 0;
  let previous = null;
  for (const point of points) {
    const running = eventState(point, 'fan');
    if (running !== null) observed++;
    if (running) active++;
    if (running && previous === false) starts++;
    previous = running;
  }
  write('fan-summary', observed
    ? `Около ${number.format(active * history.stepSeconds / 3600)} ч работы · ${starts} включений по замерам · ${number.format(100 * active / observed)} % времени с известным состоянием`
    : 'Нет достоверных данных о работе вентилятора');
}

function exportHistory(points, firstIndex) {
  const rows = ['Секунд до последнего замера;Подвал °C;Улица °C;Подвал г/м³;Улица г/м³;Вентилятор'];
  points.forEach((point, index) => {
    const seconds = (history.points.length - 1 - firstIndex - index) * history.stepSeconds;
    const readings = point.slice(0, 4).map((value, column) =>
      point[5] & (1 << (column % 2)) ? (value / 100).toFixed(2).replace('.', ',') : '');
    const state = eventState(point, 'fan');
    rows.push([seconds, ...readings, state === null ? '' : Number(state)].join(';'));
  });
  const url = URL.createObjectURL(new Blob(['\uFEFF', rows.join('\r\n')], {type: 'text/csv;charset=utf-8'}));
  const link = document.createElement('a');
  link.href = url;
  link.download = 'dehumidifier-history.csv';
  link.click();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
}
byId('history-export').addEventListener('click', () => exportHistory(history.points, 0));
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
  byId('settings-export').disabled = false;
  byId('settings-import').disabled = false;
  fields.forEach(name => {
    input(name).value = name === 'timezone' ? Number((config.timezone / 60).toFixed(6)) : config[name];
  });
  Object.keys(flags).forEach(name => { input(name).checked = checkedValue(name, config); });
  showThresholds();
  editing = false;
}

byId('settings-export').addEventListener('click', () => {
  if (!saved) return;
  const url = URL.createObjectURL(new Blob([JSON.stringify(saved, null, 2)], {type: 'application/json'}));
  const link = document.createElement('a');
  link.href = url;
  link.download = 'dehumidifier-settings.json';
  link.click();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
});
byId('settings-import').addEventListener('change', async event => {
  const picker = event.currentTarget;
  const file = picker.files[0];
  picker.value = '';
  if (!file || !saved || saving || settingsJob) return;
  try {
    if (file.size > 32768) throw Error('Файл слишком большой.');
    const config = JSON.parse(await file.text());
    if (saving || settingsJob || byId('settings-fields').disabled) return;
    if (!config || !Number.isInteger(config.flags) ||
        !fields.every(name => name === 'ntpServer' || ipFields.includes(name)
          ? typeof config[name] === 'string' : Number.isFinite(config[name]))) {
      throw Error('В файле отсутствуют обязательные настройки.');
    }
    for (const name of fields) {
      const field = input(name);
      field.setCustomValidity('');
      field.value = name === 'timezone' ? Number((config.timezone / 60).toFixed(6)) : config[name];
    }
    Object.keys(flags).forEach(name => { input(name).checked = checkedValue(name, config); });
    editing = true;
    showThresholds();
    settingsMessage('Настройки загружены в форму. Проверьте значения и нажмите «Сохранить».');
  } catch (error) {
    settingsMessage('Не удалось загрузить настройки. ' + error.message, true);
  }
});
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
  const changes = fields.filter(name => parameters.get(name) !== String(saved?.[name]))
    .map(name => {
      const label = input(name).labels?.[0]?.textContent.trim() || name;
      const before = name === 'timezone' ? saved.timezone / 60 : saved[name];
      return `${label}: ${before} → ${input(name).value}`;
    });
  for (const name of Object.keys(flags)) {
    if (input(name).checked === checkedValue(name, saved)) continue;
    const label = input(name).labels?.[0]?.textContent.trim() || name;
    changes.push(`${label}: ${input(name).checked ? 'вкл.' : 'выкл.'}`);
  }
  if (!changes.length) {
    settingsMessage('Изменений нет.');
    return;
  }
  if (!window.confirm('Сохранить изменения?\n\n' + changes.join('\n'))) return;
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
  if (refreshJob || saving || networkTestRunning) return refreshJob;
  const button = byId('refresh');
  button.disabled = true;
  refreshJob = (async () => {
    let status;
    try {
      status = await request('status');
      latestStatus = status;
      showStatus(latestStatus);
      write('connection', 'Осушитель 2.5 на связи');
      byId('connection').classList.remove('error');
    } catch (error) {
      write('connection', 'Нет связи с API. Показания могли устареть.');
      byId('fan-card').classList.remove('running');
      showCondensation(null);
      byId('connection').classList.add('error');
    }
    if (!includeHistory || ['home', 'history'].every(id => byId(id).hidden)) return status;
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
    return status;
  })().finally(() => {
    refreshJob = null;
    button.disabled = false;
  });
  return refreshJob;
}

async function measureNetwork(checkStatus) {
  if (networkTestRunning) return;
  networkTestRunning = true;
  const buttons = [byId('network-throughput'), byId('network-latency')];
  for (const button of buttons) button.disabled = true;
  write('network-test-result', 'Выполняется замер…');
  const controller = new AbortController();
  const options = { cache: 'no-store', signal: AbortSignal.any([controller.signal, AbortSignal.timeout(30000)]) };
  try {
    await refreshJob;
    await requestQueue;
    const start = performance.now();
    const response = await fetch('/api/diag/throughput', options);
    if (!response.ok) throw new Error(`HTTP ${response.status}`);
    const headersAt = performance.now();
    const reader = response.body.getReader();
    const expected = 1024 * 1024;
    let bytes = 0;
    let firstByteAt;
    let statusJob;
    for (;;) {
      const { done, value } = await reader.read();
      if (done) break;
      if (!value.byteLength) continue;
      bytes += value.byteLength;
      firstByteAt ??= performance.now();
      if (bytes > expected) throw new Error('Превышен размер тестового ответа.');
      if (checkStatus && !statusJob && bytes < expected) {
        // Запрос идёт вне общей очереди, пока первый сокет ещё отдаёт тестовый поток.
        const probeStart = performance.now();
        statusJob = fetch('/api/status', options).then(async status => {
          if (!status.ok) throw new Error(`HTTP ${status.status}`);
          await status.json();
          return { finished: performance.now(), started: probeStart };
        }).catch(error => ({ error: error.message }));
      }
    }
    const finished = performance.now();
    if (bytes !== expected) throw new Error('Получен неполный тестовый ответ.');
    const speed = bytes * 8 / (Math.max(1, finished - headersAt) * 1000);
    const format = (value, digits = 0) => value.toLocaleString('ru-RU', { maximumFractionDigits: digits });
    let result = `${format(speed, 2)} Мбит/с · первый байт ${format(firstByteAt - start)} мс`;
    if (checkStatus) {
      const probe = await statusJob;
      if (!probe) result += ' · поток завершился до запуска запроса статуса';
      else if (probe.error) result += ` · ошибка статуса: ${probe.error}`;
      else {
        result += ` · статус ${format(probe.finished - probe.started)} мс`;
        if (probe.finished > finished) result += ' (ответ завершился после передачи)';
      }
    }
    write('network-test-result', result);
  } catch (error) {
    write('network-test-result', `Замер не выполнен. ${error.message}`);
  } finally {
    controller.abort();
    networkTestRunning = false;
    for (const button of buttons) button.disabled = false;
  }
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
  const tabs = ['home', 'history', 'settings', 'info'];
  const tab = tabs.includes(requested) ? requested : 'home';
  closeDiagnosticHelp();
  tabs.forEach(id => {
    byId(id).hidden = id !== tab;
    const link = document.querySelector(`nav a[href="#${id}"]`);
    if (id === tab) link.setAttribute('aria-current', 'page');
    else link.removeAttribute('aria-current');
  });
  if (tab === 'settings' || (tab === 'history' && !saved)) loadSettings();
  byId(tab === 'history' ? 'history-mount' : 'overview-history').append(byId('history-content'));
  if (tab === 'home' || tab === 'history') drawHistory();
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

const systemScheme = matchMedia('(prefers-color-scheme: dark)');

function renderBrowserPreferences() {
  const {scheme = 'light', density = 'cozy'} = document.documentElement.dataset;
  document.documentElement.dataset.palette = scheme === 'system'
    ? (systemScheme.matches ? 'dark' : 'light') : scheme;
  document.querySelectorAll('[data-theme-option]').forEach(button => {
    button.setAttribute('aria-pressed', String(button.dataset.themeOption === scheme));
  });
  document.querySelectorAll('[data-density-option]').forEach(button => {
    button.setAttribute('aria-pressed', String(button.dataset.densityOption === density));
  });
  drawHistory();
}

function setBrowserPreference(name, key, value) {
  document.documentElement.dataset[name] = value;
  try { localStorage.setItem(key, value); } catch {}
  renderBrowserPreferences();
}

document.querySelectorAll('[data-theme-option]').forEach(button => {
  button.addEventListener('click', () => setBrowserPreference('scheme', colorSchemeKey, button.dataset.themeOption));
});
document.querySelectorAll('[data-density-option]').forEach(button => {
  button.addEventListener('click', () => setBrowserPreference('density', densityKey, button.dataset.densityOption));
});
systemScheme.addEventListener('change', () => {
  if (document.documentElement.dataset.scheme === 'system') renderBrowserPreferences();
});
renderBrowserPreferences();
modes.forEach((name, value) => input('mode').add(new Option(name, value)));
form.addEventListener('submit', saveSettings);
form.addEventListener('input', event => {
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
byId('network-throughput').onclick = () => measureNetwork(false);
byId('network-latency').onclick = () => measureNetwork(true);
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
  write(statusId, 'Проверка нуля ACS758…');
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
        2: `Проверка завершена. Нулевое смещение: ${number.format(result.offset / 10)} мВ.`,
        3: 'Проверка доступна при выключенном реле и после завершения самотеста.',
        4: 'Для проверки включите автоматическое смещение ACS758 в настройках.',
        5: 'Не удалось получить достоверное нулевое смещение ACS758.'
      };
      write(statusId, messages[result.status] || 'Результат калибровки недоступен.');
      if (result.status === 2) refresh(false);
      return;
    }
    write(statusId, 'Контроллер не подтвердил результат проверки.');
  } catch {
    write(statusId, 'Не удалось запустить проверку нуля ACS758.');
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

new ResizeObserver(drawHistory).observe(byId('history-content'));
setInterval(() => {
  if (!document.hidden && latestStatus?.ventilationSeconds > 0) refresh(Boolean(latestStatus.autoUpdate));
  else if (!document.hidden && (!latestStatus || latestStatus.autoUpdate)) refresh();
}, 60000);
showTab();
