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

/** Содержит HTML, стили и сценарии встроенной веб-страницы. */

#include "web_pages.h"

const char indexMain0[] =
"<!doctype html><html lang=\"ru\"><head><meta charset=\"utf-8\">"
"<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
"<title>Осушитель 2.5</title><style>"
"*{box-sizing:border-box}body{margin:0;background:#f3f6fb;color:#172033;"
"font:14px Arial,sans-serif}.page{max-width:1500px;margin:0 auto;padding:18px}"
".top,.card,.panel{background:#fff;border:1px solid #dce3ed;border-radius:12px;"
"box-shadow:0 2px 8px #13233b0d}.top{padding:15px 20px;display:flex;align-items:center;"
"justify-content:space-between;gap:18px}.title{font-size:23px;font-weight:700;white-space:nowrap}"
".badges{display:flex;align-items:center;justify-content:flex-end;gap:10px;flex-wrap:wrap}"
".badge{padding:8px 11px;background:#f4f7fb;border:1px solid #e1e7ef;border-radius:8px;white-space:nowrap}"
".good{color:#16803c;font-weight:700}.bad{color:#c62828;font-weight:700}"
".toolbar{display:flex;align-items:center;gap:12px;margin:14px 0;padding:12px 16px}"
".toolbar label{font-weight:600}.toolbar select,.toolbar button{font:inherit;padding:7px 10px;"
"border:1px solid #c8d2df;border-radius:7px;background:#fff}.toolbar button,.save{"
"background:#1769d2;color:white;border:0;border-radius:7px;padding:9px 18px;font-weight:700;cursor:pointer}"
".toggle{margin-left:auto;font-weight:400!important}.readings,.charts{display:grid;grid-template-columns:1fr 1fr;gap:14px}"
".sensor{padding:0;overflow:hidden}.sensor h2{margin:0;padding:12px 16px;font-size:19px}"
".basement h2{color:#c62828;background:#fff0f1}.street h2{color:#1769d2;background:#edf5ff}"
".values{display:grid;grid-template-columns:1fr 1fr 1fr;padding:18px 10px;text-align:center}"
".metric{padding:0 10px;border-right:1px solid #e1e6ee}.metric:last-child{border:0}"
".metric span{display:block;color:#586579;font-size:13px;margin-bottom:8px}"
".metric strong{font-size:25px;white-space:nowrap}.basement .metric:first-child strong{color:#c62828}"
".street .metric:first-child strong{color:#1769d2}.charts{margin-top:14px}.chart{padding:13px 15px}"
".chart h3{margin:0 0 9px;font-size:16px}.chart svg{display:block;width:100%;height:auto}"
".grid{stroke:#e6ebf2;stroke-width:1}.axis{fill:#637083;font-size:11px}"
".inside,.outside{fill:none;stroke-width:2.5;stroke-linecap:round}.inside{stroke:#d92f43}.outside{stroke:#1976e8}"
".legend{font-size:12px;color:#465367;display:flex;gap:18px;justify-content:flex-end;margin-bottom:4px}"
".errors{margin-top:14px;padding:11px 16px;display:flex;align-items:center;gap:22px;flex-wrap:wrap}"
".errors b{margin-right:auto}.settings{margin-top:14px;padding:15px}.settings h2{margin:0 0 12px;font-size:19px}"
".settings-grid{display:grid;grid-template-columns:repeat(4,minmax(0,1fr));gap:12px}"
".group{border:1px solid #e0e6ee;border-radius:9px;padding:12px;min-width:0}"
".group h3{font-size:15px;margin:0 0 10px}.setting-row{display:flex;align-items:center;"
"justify-content:space-between;gap:8px;margin:8px 0;font-size:13px}.setting-row span{flex:1}"
".setting-row input[type=text]{width:100px;max-width:45%;padding:6px;border:1px solid #c8d2df;"
"border-radius:5px;font:inherit}.setting-row input[type=checkbox]{width:17px;height:17px;accent-color:#1769d2}"
".save-row{display:flex;justify-content:flex-end;margin-top:12px}.foot{color:#667386;font-size:12px;"
"text-align:right;padding:10px 2px}.ok{color:#16803c}.fault{color:#c62828}"
"@media(max-width:900px){.settings-grid{grid-template-columns:1fr 1fr}.page{padding:10px}}"
"@media(max-width:620px){.top{align-items:flex-start;flex-direction:column}.badges{justify-content:flex-start}"
".readings,.charts,.settings-grid{grid-template-columns:1fr}.values{padding:13px 4px}"
".metric{padding:0 4px}.metric strong{font-size:19px}.toolbar{flex-wrap:wrap}.toggle{margin-left:0}}"
"</style></head><body><main class=\"page\"><header class=\"top\"><div class=\"title\">Осушитель 2.5</div><div class=\"badges\">"; /**< Начальная часть встроенной HTML-страницы. */

const char indexMain1[] = "</div></header>"; /**< Средняя часть встроенной HTML-страницы. */
const char indexMain3[] = "</main></body></html>"; /**< Заключительная часть встроенной HTML-страницы. */
