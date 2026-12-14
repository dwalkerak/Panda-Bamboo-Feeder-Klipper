// Web UI served at "/". Polls /api/status and /api/log.
#pragma once

#include <pgmspace.h>

const char kIndexHtml[] PROGMEM = R"HTML(<!doctype html>
<html lang="zh-Hant"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>PBF 喂竹器</title>
<style>
:root{--bg:#f4f5f7;--card:#fff;--fg:#1d2330;--mut:#667085;--acc:#2f7d4f;--warn:#b42318;--bd:#e3e6ea;--orange:#e07b12;
--danger:#b42318;--g-motor:#ecf6ef;--g-speed:#fcefed;--g-screen:#edf2fb;--g-prn:#fbf5e6;--g-bff:#f1e8fa}
@media (prefers-color-scheme:dark){:root{--bg:#111418;--card:#1a1f26;--fg:#e8eaed;--mut:#98a2b3;--acc:#3fa86a;--warn:#f97066;--bd:#2a313b;
--danger:#c8322a;--g-motor:#17271e;--g-speed:#2c1b1c;--g-screen:#18212f;--g-prn:#2a2416;--g-bff:#302441}}
*{box-sizing:border-box}
body{margin:0;font:15px/1.45 system-ui,-apple-system,"Noto Sans TC","PingFang TC",sans-serif;background:var(--bg);color:var(--fg)}
main{max-width:720px;margin:0 auto;padding:12px 16px 40px}
h1{font-size:18px;margin:4px 0 12px;display:flex;align-items:center;gap:6px;flex-wrap:wrap}
button.lang{margin-left:auto;padding:4px 12px;font-size:13px;font-weight:400}
h2{font-size:14px;margin:0 0 10px;color:var(--mut);font-weight:600}
.card{background:var(--card);border:1px solid var(--bd);border-radius:10px;padding:14px;margin-bottom:12px}
#state{font-size:26px;font-weight:700}
#msg{color:var(--mut);min-height:1.4em}
.sens{display:flex;gap:8px;flex-wrap:wrap;margin-top:10px}
.pill{border:1px solid var(--bd);border-radius:99px;padding:3px 10px;font-size:13px}
.pill.on{background:var(--acc);color:#fff;border-color:var(--acc)}
.btns{display:grid;grid-template-columns:repeat(auto-fill,minmax(110px,1fr));gap:8px}
button{font:inherit;padding:10px;border-radius:8px;border:1px solid var(--bd);background:var(--card);color:var(--fg);cursor:pointer}
button.pri{background:var(--acc);color:#fff;border-color:var(--acc)}
button.warn{border-color:var(--warn);color:var(--warn)}
button.orange{background:var(--orange);color:#fff;border-color:var(--orange)}
button.danger{background:var(--danger);color:#fff;border-color:var(--danger)}
.btns.two{grid-template-columns:1fr 1fr}
button.hold{padding:18px 10px;user-select:none;-webkit-user-select:none;-webkit-touch-callout:none;touch-action:none}
button.hold.active{outline:3px solid var(--fg)}
button:disabled{opacity:.4;cursor:not-allowed}
h3{font-size:13px;margin:14px 0 2px;color:var(--mut)}
#lockmsg{color:var(--warn);font-weight:600}
.dist{display:flex;gap:8px;align-items:center;margin-top:8px}
.dist button{flex:1}
.dist input{width:90px}
label{display:flex;justify-content:space-between;align-items:center;gap:10px;padding:7px 0;border-bottom:1px solid var(--bd)}
input,select{font:inherit;padding:6px;border-radius:6px;border:1px solid var(--bd);background:var(--bg);color:var(--fg);width:130px}
input[type=checkbox]{width:auto;transform:scale(1.2)}
pre{background:var(--bg);border-radius:8px;padding:8px;height:260px;overflow:auto;font-size:12px;margin:8px 0 0;white-space:pre-wrap;word-break:break-all}
.grp{border-radius:8px;padding:2px 10px 4px;margin:0 0 10px}
.grp h3{margin:8px 0 0}
.grp label:last-child{border-bottom:0}
.grp input,.grp select{background:var(--card)}
.q{position:relative;width:20px;height:20px;padding:0;margin-left:5px;vertical-align:-3px;border-radius:50%;
border:1.5px solid var(--mut);background:none;color:var(--mut);font-size:12px;font-weight:700;line-height:1}
.q::after{content:'';position:absolute;inset:-10px}
.q[aria-expanded=true]{background:var(--acc);border-color:var(--acc);color:#fff}
.help{font-size:13px;background:var(--card);border:1px solid var(--bd);border-radius:6px;padding:8px 10px;margin:6px 0}
.grp.motor{background:var(--g-motor)}.grp.speed{background:var(--g-speed)}
.grp.screen{background:var(--g-screen)}.grp.prn{background:var(--g-prn)}
.grp.bff{background:var(--g-bff)}
.row{display:flex;gap:8px;align-items:center;flex-wrap:wrap}
.mut{color:var(--mut);font-size:13px}
.tests{display:grid;gap:8px}
button.test{text-align:left;display:flex;flex-direction:column;gap:2px}
button.test span{font-size:13px;color:var(--mut)}
button.test.run{border-color:var(--warn);color:var(--warn)}
#tprog{margin-top:8px;font-weight:600;min-height:1.4em}
#tres{margin-top:4px}
.res-ok{color:var(--acc);font-weight:700}
.res-bad{color:var(--warn);font-weight:700}
</style></head><body><main>
<h1>Panda Bamboo Feeder <span class="mut" id="fw"></span><button type="button" id="langbtn" class="lang">English</button></h1>

<div class="card">
  <div id="state">連線中…</div>
  <div id="msg"></div>
  <div class="sens">
    <span class="pill" id="s_in1">入料口</span><span class="pill" id="s_in2">齒輪</span>
    <span class="pill" id="s_hub_main" hidden>Hub</span><span class="pill" id="s_hub_ext" hidden>Ext</span>
    <span class="pill" id="s_buf">緩衝</span>
  </div>
  <div class="sens">
    <span class="pill" id="s_drv">馬達電源24V</span><span class="pill" id="s_k1">%P</span>
  </div>
  <div class="mut" id="info" style="margin-top:8px"></div>
</div>

<div class="card"><h2>統計（存在 flash）</h2>
  <div id="stats" class="mut">讀取中…</div>
  <div class="row" style="margin-top:8px">
    <button class="danger" data-cmd="stats_clear" data-confirm="清除所有統計？這個動作無法復原。">清除統計</button>
    <button id="logbtn" type="button" aria-controls="log" style="margin-left:auto"></button>
  </div>
  <pre id="log" hidden></pre>
</div>

<div class="card"><h2>操作</h2>
  <div id="lockmsg"></div>
  <div class="btns two">
    <button class="pri hold lockable" id="hold_feed">按住進料</button>
    <button class="orange hold lockable" id="hold_back">按住退料</button>
  </div>
  <div class="dist">
    <button class="pri lockable" id="dist_feed">距離進料</button>
    <input type="number" id="load_mm" min="1" max="10000"><span>mm</span>
  </div>
  <div class="dist">
    <button class="orange lockable" id="dist_back">距離退料</button>
    <input type="number" id="unload_mm" min="1" max="10000"><span>mm</span>
  </div>
  <div class="btns" style="margin-top:8px">
    <button class="warn" data-cmd="stop">停止／解除警報</button>
    <button id="freebtn" data-cmd="free">放開齒輪</button>
    <button id="statebtn" data-cmd="stage" disabled>暫停緩衝補料</button>
    <button data-cmd="beep">測試蜂鳴器</button>
  </div>
  <div id="actmsg" style="min-height:1.4em;margin-top:8px;font-weight:600"></div>
  <p class="mut" data-en="Path length calibration is automatic by default; with “Lock load/unload distances” ticked, full loads and unloads use only your distances and never rewrite them.<br>
  Release gear: the motor is switched off so the gear spins freely and the printer pulls the filament out itself (for tip forming). It grips again after the timeout or on any key.
  <code>M117 PBF:FREE</code> in the unload G-code releases it automatically, and a bare <code>M117</code> at the end grips again
  — for 60 s after FREE there are no automatic refills; if %P starts a real print, that guard ends at once and refills resume.
  Before a load or a long retraction, <code>M117 PBF:FOLLOW</code> keeps both sides in sync in either direction;
  upper or lower case both work. Without a FREE marker, a followed retraction longer than the set length also switches to release.">路徑長度校準預設是自動的；勾選「鎖定進退料距離」後，完整進退料都只用你設定的距離，不再自動改寫。<br>
  放開齒輪：馬達斷電讓齒輪空轉，印表機自己把料拉出來（尖端成形用）。逾時或按任一鍵就會夾回來。
  退料 G-code 裡放 <code>M117 PBF:FREE</code> 就會自動放開，結尾 <code>M117</code> 清掉就夾回來
  —— FREE 觸發後 60 秒內不會自動輔助進料；若 %P 開始正式列印，會立刻取消保護並恢復輔助進料。
  進料或長距離回抽前可放 <code>M117 PBF:FOLLOW</code>，讓兩邊雙向同步；
  大小寫皆可。沒有 FREE 訊號時，跟隨回抽累計超過設定長度也會改成放開。</p>
</div>

<div class="card"><h2>安裝測試</h2>
  <p class="mut" data-en="Before you start: the filament is at the %P extruder and gripped (with a filament sensor, it must show filament), %P is not printing, and the feeder is READY or STAGED.
  Results are saved to the settings automatically. Any key on the feeder, or the same button again, stops a test.">開始前：耗材已經送到 %P 擠出機並被夾住（有用耗材感測器的話要顯示有料）、%P 沒在列印、喂竹器在待命或就緒。
  結果會自動存進設定。測試中按喂竹器任一鍵、或再按一次同一個按鈕就會中止。</p>
  <div class="tests">
    <button class="test lockable" data-test="fulltest" data-kind="full"><b>綜合測試</b>
      <span>第一次安裝用這個：先跑緩衝量測試，再用新的停駐量跑壓力測試，最後給一份總結。約 4～8 分鐘，會加熱噴頭、用掉約 30cm 耗材</span></button>
    <button class="test lockable" data-test="btest" data-kind="buffer"><b>緩衝量測試</b>
      <span>把活動件推到底量行程，自動設定停駐量（外側留 5mm 吸收回抽）。約 20 秒，不花耗材、不用加熱</span></button>
    <button class="test lockable" data-test="ptest" data-kind="pressure"><b>壓力測試</b>
      <span>找出推得動活動件、待機夾得住耗材的最低電流（待機依 60、90、120、150、180、200、250mA… 往上找）。推料加 1 級、夾持加 2 格餘裕。約 4～8 分鐘，會加熱噴頭、用掉約 30cm 耗材</span></button>
  </div>
  <div id="tprog"></div>
  <div id="tres"></div>
</div>

<div class="card"><h2>設定</h2>
<form id="cfg">
  <p class="mut" style="margin:0 0 8px" data-en="The two current-level menus apply as soon as you change them; everything else needs “Save settings” at the bottom.
  Fields with a <b>?</b> are easy to get wrong: tap it for an explanation.">兩個電流級別選單改了就立即套用；其他欄位要按最下面的「儲存設定」。
  有 <b>?</b> 的欄位比較容易設錯，點一下看說明。</p>
  <div class="grp motor"><h3>馬達與緩衝</h3>
  <label>壓力級別<select name="pressure"></select></label>
  <label>進退料電流級別<select name="move_level"></select></label>
  <label>待機夾持電流 (mA)<input type="number" name="hold_ma" min="50" max="700"></label>
  <label>緩衝停駐量 (mm)<input type="number" name="overfeed_mm" min="0" max="25"></label>
  <label>卡料判定長度 (mm)<input type="number" name="stuck_mm" min="30" max="500"></label>
  <label>預載長度 (mm)<input type="number" name="preload_mm" min="0" max="300"></label>
  <label>空閒時放鬆馬達<input type="checkbox" name="idle_release"></label>
  <label>%P 閒置時省電待機（放開齒輪）<input type="checkbox" name="standby"></label>
  <label>閒置多久進入省電待機 (分鐘)<input type="number" name="standby_min" min="1" max="120"></label>
  <label>馬達方向反轉<input type="checkbox" name="invert_dir"></label>
  <label>每 mm 步數<input type="number" name="steps_mm" step="0.1" min="50" max="1000"></label>
  </div>
  <div class="grp speed"><h3>速度</h3>
  <label>輔助進料速度 (mm/s)<input type="number" name="buffer_speed" min="5" max="60"></label>
  <label>手動送料速度 (mm/s)<input type="number" name="load_speed" min="5" max="60"></label>
  <label>退料速度 (mm/s)<input type="number" name="unload_speed" min="5" max="60"></label>
  </div>
  <div class="grp screen"><h3>螢幕與蜂鳴器</h3>
  <label>螢幕亮度：一般 (%)<input type="number" name="brightness" min="5" max="100"></label>
  <label>螢幕亮度：待命 READY (%)<input type="number" name="brightness_ready" min="0" max="100"></label>
  <label>螢幕亮度：輔助進料時 (%)<input type="number" name="brightness_active" min="5" max="100"></label>
  <label>蜂鳴器<input type="checkbox" name="buzzer"></label>
  </div>
  <div class="grp prn"><h3>印表機連線（Klipper / Moonraker）</h3>
  <label>啟用<input type="checkbox" name="k1_enabled"></label>
  <label>印表機名稱（英數，最多 12 字）<input name="printer_name" maxlength="12" autocomplete="off"></label>
  <label>%P 位址（IP 或主機名稱）<input name="printer_host" autocomplete="off"></label>
  <label>連接埠（Moonraker，通常 7125）<input type="number" name="printer_port" min="1" max="65535"></label>
  <label>API key（Moonraker 拒絕連線時才需要）<input name="api_key" type="password" autocomplete="new-password"></label>
  <div class="row" id="keyrow" style="margin:6px 0" hidden><button type="button" id="keyclr">清除 API key</button><span class="mut">留空儲存＝不變</span></div>
  <label>耗材感測器（判斷料到擠出機）<select name="sensor"></select></label>
  <label>列印中鎖定按鍵與網頁進退料<input type="checkbox" name="lock_printing"></label>
  <label>卡料時暫停 %P<input type="checkbox" name="pause_on_stuck"></label>
  <label>卡料時推播<input type="checkbox" name="notify_on_stuck"></label>
  <label>列印中擠出這麼多還沒輔助進料就警報 (mm，0＝關閉)<input type="number" name="nofeed_mm" min="0" max="2000"></label>
  <label>進料到擠出機自動停（耗材感測器）<input type="checkbox" name="stop_at_extruder"></label>
  <label>感測器偵測到料後再送 (mm，最多 5000)<input type="number" name="extruder_extra_mm" min="0" max="5000"></label>
  <label>路徑校準餘裕 (mm)<input type="number" name="path_margin_mm" min="0" max="250"></label>
  <label>鎖定進退料距離（禁止自動校準）<input type="checkbox" name="lock_move_distance"></label>
  <label>壓力測試噴頭溫度 (C)<input type="number" name="ptest_temp" min="150" max="300"></label>
  <label>%P 回抽時同步倒轉（非列印中）<input type="checkbox" name="retract_sync"></label>
  <label>%P 退料時放開齒輪（M117 PBF:FREE）<input type="checkbox" name="free_on_unload"></label>
  <label>放開齒輪逾時 (秒)<input type="number" name="free_timeout_s" min="5" max="600"></label>
  <label>沒有訊號時靠回抽長度判斷<input type="checkbox" name="free_on_retract"></label>
  <label>判定為退料的回抽長度 (mm)<input type="number" name="free_retract_mm" min="10" max="200"></label>
  <label>耗材用完時推播<input type="checkbox" name="notify_runout"></label>
  <div class="row" style="margin:8px 0 6px"><button type="button" data-cmd="notify_test">測試推播</button><span class="mut">需要 Mobileraker Companion</span></div>
  </div>
  <div class="grp bff"><h3>BFF: Bamboo Force Feeder</h3>
  <label>IN2 無料時立即停止退料<input type="checkbox" name="stop_unload_at_in2"></label>
  <label>Hub 感測器偵測到耗材時重算進料距離<input type="checkbox" name="feed_distance_from_hub_main"></label>
  <label>Hub 感測器無料時停止退料<input type="checkbox" name="stop_unload_at_hub_main"></label>
  <label>Hub 感測器無料後額外退料 (mm)<input type="number" name="hub_main_unload_extra_mm" min="0" max="1000" step="1"></label>
  <label>Moonraker 輪詢間隔 (ms)<input type="number" name="moonraker_poll_interval_ms" min="50" max="1000" step="1" required></label>
  <label>Moonraker POST 失敗後重試間隔 (ms)<input type="number" name="moonraker_post_retry_ms" min="100" max="60000" step="1" required></label>
  <label>Moonraker POST 讀取逾時 (ms)<input type="number" name="moonraker_post_timeout_ms" min="100" max="5000" step="1" required></label>
  <label>啟用 Klipper 巨集連結<input type="checkbox" name="macro_link_enabled"></label>
  <label>供料器名稱<input name="macro_link_name" maxlength="24" required pattern="[A-Za-z][A-Za-z0-9_]*" autocapitalize="none" spellcheck="false"></label>
  <label>遠端 Hub 供料器位址<input name="remote_hub_address" maxlength="15" inputmode="decimal" spellcheck="false"></label>
  </div>
  <div class="row" style="margin-top:10px"><button class="pri" type="submit">儲存設定</button><span class="mut" id="cfgmsg"></span></div>
</form></div>

<div class="card"><h2>WiFi</h2>
<form id="wifi">
  <label>名稱 (SSID)<input name="ssid" autocomplete="off"></label>
  <label>密碼<input name="pass" type="password" autocomplete="new-password"></label>
  <div class="row" style="margin-top:10px"><button type="submit">儲存並重新開機</button></div>
</form>
<form id="hotspot">
  <h3>本機 WiFi 熱點</h3>
  <label>熱點名稱 (SSID)<input name="hotspot_ssid" maxlength="32" autocomplete="off" placeholder="PBF-xxxx"></label>
  <label>熱點密碼<input name="hotspot_password" type="password" minlength="8" maxlength="63" autocomplete="new-password"></label>
  <label>連上外部網路時關閉熱點<input name="disable_hotspot_on_sta" type="checkbox"></label>
  <label>連上 USB 時關閉 WiFi<input name="disable_wifi_on_usb" type="checkbox"></label>
  <div class="row" style="margin-top:10px">
    <button type="submit">儲存熱點設定</button>
    <button type="button" id="hotspot-clear" hidden>恢復預設熱點密碼</button>
  </div>
  <p id="hotspot-msg" class="mut" role="status"></p>
</form></div>

<div class="card"><h2>韌體更新</h2>
  <div class="row"><input type="file" id="fwfile" accept=".bin" style="width:auto"><button id="fwbtn">上傳</button></div>
  <div class="mut" id="fwmsg">選擇 firmware.bin 上傳，完成後會自動重新開機。</div>
</div>
</main>
<script>
const $=s=>document.querySelector(s);
// Language. The device setting decides (push notifications follow it too); the URL or this
// browser's last choice gives it before the settings arrive, so the page does not flicker.
let EN=false;
{const q=new URLSearchParams(location.search).get('lang');
  if(q)EN=q==='en';else try{EN=localStorage.getItem('pbf_lang')==='en'}catch(e){}}
const L=(zh,en)=>EN?en:zh;
function setLang(en){try{localStorage.setItem('pbf_lang',en?'en':'zh')}catch(e){}location.replace('?lang='+(en?'en':'zh'))}
// The page is written in Chinese; in English every text node found here is swapped, and
// paragraphs with markup carry their English in data-en.
const EN_TEXT={'連線中…':'Connecting…','入料口':'Inlet','齒輪':'Gear','緩衝':'Buffer','馬達電源24V':'Motor 24V',
'統計（存在 flash）':'Statistics (stored in flash)','讀取中…':'Loading…','清除統計':'Clear statistics',
'清除所有統計？這個動作無法復原。':'Clear all statistics? This cannot be undone.',
'操作':'Controls','按住進料':'Hold to feed','按住退料':'Hold to retract','距離進料':'Feed distance',
'距離退料':'Retract distance','停止／解除警報':'Stop / clear alarm','放開齒輪':'Release gear','測試蜂鳴器':'Test buzzer',
'安裝測試':'Setup tests','綜合測試':'Full test','緩衝量測試':'Buffer travel test','壓力測試':'Pressure test',
'第一次安裝用這個：先跑緩衝量測試，再用新的停駐量跑壓力測試，最後給一份總結。約 4～8 分鐘，會加熱噴頭、用掉約 30cm 耗材':
'Use this on first install: runs the buffer travel test, then the pressure test with the new parking amount, then gives a summary. About 4–8 minutes; heats the nozzle and uses about 30 cm of filament',
'把活動件推到底量行程，自動設定停駐量（外側留 5mm 吸收回抽）。約 20 秒，不花耗材、不用加熱':
'Pushes the carriage to the end to measure its travel and sets the parking amount (5 mm left outside for retractions). About 20 s, no filament used, no heating',
'找出推得動活動件、待機夾得住耗材的最低電流（待機依 60、90、120、150、180、200、250mA… 往上找）。推料加 1 級、夾持加 2 格餘裕。約 4～8 分鐘，會加熱噴頭、用掉約 30cm 耗材':
'Finds the lowest currents that still push the carriage and hold the filament at standstill (holding tries 60, 90, 120, 150, 180, 200, 250 mA… upwards). Adds 1 level of margin to pushing and 2 steps to holding. About 4–8 minutes; heats the nozzle and uses about 30 cm of filament',
'設定':'Settings','馬達與緩衝':'Motor and buffer','速度':'Speed','螢幕與蜂鳴器':'Screen and buzzer',
'印表機連線（Klipper / Moonraker）':'Printer link (Klipper / Moonraker)',
'壓力級別':'Pressure level','進退料電流級別':'Load/unload current level','待機夾持電流 (mA)':'Holding current (mA)',
'緩衝停駐量 (mm)':'Buffer parking amount (mm)','卡料判定長度 (mm)':'Jam length (mm)','預載長度 (mm)':'Preload length (mm)',
'空閒時放鬆馬達':'Release motor when idle','%P 閒置時省電待機（放開齒輪）':'Standby while %P is idle (gear released)',
'閒置多久進入省電待機 (分鐘)':'Idle time before standby (min)','馬達方向反轉':'Reverse motor direction','每 mm 步數':'Steps per mm',
'輔助進料速度 (mm/s)':'Refill speed (mm/s)','手動送料速度 (mm/s)':'Manual feed speed (mm/s)','退料速度 (mm/s)':'Retract speed (mm/s)',
'螢幕亮度：一般 (%)':'Screen brightness: normal (%)','螢幕亮度：待命 READY (%)':'Screen brightness: READY (%)',
'螢幕亮度：輔助進料時 (%)':'Screen brightness: during refills (%)','蜂鳴器':'Buzzer','啟用':'Enabled',
'印表機名稱（英數，最多 12 字）':'Printer name (letters and digits, max 12)','%P 位址（IP 或主機名稱）':'%P address (IP or host name)',
'連接埠（Moonraker，通常 7125）':'Port (Moonraker, usually 7125)','API key（Moonraker 拒絕連線時才需要）':'API key (only if Moonraker refuses the feeder)',
'清除 API key':'Clear API key','留空儲存＝不變':'Empty = keep the stored key','耗材感測器（判斷料到擠出機）':'Filament sensor (filament at the extruder)',
'列印中鎖定按鍵與網頁進退料':'Lock keys and web moves while printing','卡料時暫停 %P':'Pause on Jam','卡料時推播':'Notify on Jam',
'列印中擠出這麼多還沒輔助進料就警報 (mm，0＝關閉)':'No-feed alarm after this much extrusion (mm, 0 = off)',
'進料到擠出機自動停（耗材感測器）':'Stop loading at the extruder (filament sensor)','感測器偵測到料後再送 (mm，最多 5000)':'Feed on after the sensor triggers (mm, max 5000)',
'路徑校準餘裕 (mm)':'Path calibration margin (mm)','鎖定進退料距離（禁止自動校準）':'Lock load/unload distances (no auto calibration)',
'IN2 無料時立即停止退料':'Stop unloading immediately when IN2 clears',
'Hub 感測器偵測到耗材時重算進料距離':'Reset feed distance when Hub sensor detects filament',
'Hub 感測器無料時停止退料':'Stop unload when Hub sensor clears',
'Hub 感測器無料後額外退料 (mm)':'Extra retraction after Hub sensor clears (mm)',
'Moonraker 輪詢間隔 (ms)':'Moonraker polling interval (ms)',
'Moonraker POST 失敗後重試間隔 (ms)':'Moonraker POST retry delay (ms)',
'Moonraker POST 讀取逾時 (ms)':'Moonraker POST read timeout (ms)',
'啟用 Klipper 巨集連結':'Enable Klipper Macro Link',
'供料器名稱':'Feeder Name',
'遠端 Hub 供料器位址':'Remote hub feeder address',
'壓力測試噴頭溫度 (C)':'Pressure test nozzle temperature (C)','%P 回抽時同步倒轉（非列印中）':'Follow %P retractions (not while printing)',
'%P 退料時放開齒輪（M117 PBF:FREE）':'Release the gear when %P unloads (M117 PBF:FREE)','放開齒輪逾時 (秒)':'Release timeout (s)',
'沒有訊號時靠回抽長度判斷':'Without a marker, detect unloads by retraction length','判定為退料的回抽長度 (mm)':'Retraction that counts as an unload (mm)',
'耗材用完時推播':'Notify when the filament runs out','測試推播':'Test notification','需要 Mobileraker Companion':'Needs Mobileraker Companion',
'儲存設定':'Save settings','名稱 (SSID)':'Name (SSID)','密碼':'Password','儲存並重新開機':'Save and restart',
'本機 WiFi 熱點':'Local Wi-Fi Hotspot','熱點名稱 (SSID)':'Hotspot Name (SSID)','熱點密碼':'Hotspot Password',
'連上外部網路時關閉熱點':'Disable Hotspot when Connected to Remote Network',
'連上 USB 時關閉 WiFi':'Disable Wi-Fi when Connected to USB',
'儲存熱點設定':'Save Hotspot Settings','恢復預設熱點密碼':'Restore Default Hotspot Password',
'韌體更新':'Firmware update','上傳':'Upload','選擇 firmware.bin 上傳，完成後會自動重新開機。':'Choose firmware.bin to upload. The feeder restarts when it is done.'};
if(EN){
  document.documentElement.lang='en';document.title='PBF feeder';
  document.querySelectorAll('[data-en]').forEach(e=>e.innerHTML=e.dataset.en);
  const w=document.createTreeWalker(document.body,NodeFilter.SHOW_TEXT);let n;
  while(n=w.nextNode()){const k=n.nodeValue.trim();if(k&&EN_TEXT[k]!==undefined)n.nodeValue=n.nodeValue.replace(k,()=>EN_TEXT[k])}
  document.querySelectorAll('[data-confirm]').forEach(e=>e.dataset.confirm=EN_TEXT[e.dataset.confirm]||e.dataset.confirm);
}
$('#langbtn').textContent=L('English','中文');
$('#langbtn').onclick=async()=>{try{await post('/api/settings',{english:EN?0:1})}catch(e){}setLang(!EN)};
// The printer's name from the settings replaces every %P on the page.
let PN='Printer';
const P=t=>t.replace(/%P/g,PN);
const tpl=[];{const w=document.createTreeWalker(document.body,NodeFilter.SHOW_TEXT);let n;
  while(n=w.nextNode())if(n.nodeValue.includes('%P')&&n.parentNode.nodeName!=='SCRIPT')tpl.push([n,n.nodeValue])}
function applyName(){tpl.forEach(([n,t])=>n.nodeValue=P(t))}
applyName();
const NAMES=L({"NO POWER":"馬達沒有電源（24V？）","EMPTY":"無料","INSERTING":"咬料中","PUSH IN":"請把耗材再推進去",
"PRELOAD":"預載中","STAGED":"就緒（緩衝暫停，可換管）","LOADING":"送料中","READY":"待命（緩衝啟動）","FEEDING":"輔助進料中","STANDBY":"省電待機（齒輪放開）",
"RUNOUT":"斷料：交給 %P 處理","UNLOADING":"退料中","UNLOADED":"已退料","STUCK!":"卡料！","ERROR":"錯誤",
"FOLLOW":"同步 %P 進退料中","FREE":"齒輪放開（印表機自己拉）"},
{"NO POWER":"No motor power (24 V?)","EMPTY":"Empty","INSERTING":"Gripping filament","PUSH IN":"Push the filament in further",
"PRELOAD":"Preloading","STAGED":"Staged (buffer paused, tube can be swapped)","LOADING":"Loading","READY":"Ready (buffer on)","FEEDING":"Topping up","STANDBY":"Standby (gear released)",
"RUNOUT":"Runout: %P takes over","UNLOADING":"Unloading","UNLOADED":"Unloaded","STUCK!":"Jam!","ERROR":"Error",
"FOLLOW":"Following %P","FREE":"Gear released (printer pulls)"});
const K1NAMES=L({"printing":"列印中","paused":"暫停","standby":"閒置","complete":"完成","cancelled":"已取消","error":"錯誤","off":"未啟用","not connected":"未連線","feeder not selected":"供料器未選取","unauthorized":"被拒絕（要 API key）"},
{"printing":"printing","paused":"paused","standby":"idle","complete":"complete","cancelled":"cancelled","error":"error","off":"off","not connected":"not connected","unauthorized":"refused (needs API key)"});
async function get(p){const r=await fetch(p,{cache:'no-store'});return r.json()}
async function post(p,b){const r=await fetch(p,{method:'POST',body:new URLSearchParams(b)});const data=await r.json();
  if(!r.ok)throw new Error((data.error||L('請求失敗','request failed'))+(data.field?L('：',': ')+data.field:''));return data}
const mmss=t=>Math.floor(t/60)+':'+String(t%60).padStart(2,'0');
function pill(id,on,txt){const e=$(id);e.classList.toggle('on',!!on);if(txt)e.textContent=txt}
async function refresh(){
  try{
    const s=await get('/api/status');
    $('#state').textContent=P(NAMES[s.state]||s.state);
    $('#state').style.color=s.alarm?'var(--warn)':'';
    $('#msg').textContent=s.msg+(s.menu?L('（喂竹器正在設定選單中）',' (settings menu open on the feeder)'):'');
    $('#fw').textContent='v'+s.fw;
    pill('#s_in1',s.in1,s.in1?L('入料口：有料','Inlet: filament'):L('入料口：無料','Inlet: empty'));
    pill('#s_in2',s.in2,s.in2?L('齒輪：已咬料','Gear: gripped'):L('齒輪：無料','Gear: empty'));
    const hub=s.hub;
    for(const [id,label,sensor] of [['#s_hub_main','Hub','main'],['#s_hub_ext','Ext','ext']]){
      $(id).hidden=!hub;
      const on=!!hub?.[sensor];
      pill(id,on,label+(on?L('：有料',': filament'):L('：無料',': empty')));
    }
    pill('#s_buf',s.buf_full,L('緩衝：','Buffer: ')+(s.buf_rest?L('原位','home'):L('撐開','out'))+(s.buf_full?L('・有存料',' · stocked'):L('・空',' · empty')));
    pill('#s_drv',s.driver,s.driver?L('馬達電源24V','Motor 24V'):L('馬達電源24V：沒電','Motor 24V: off'));
    const k1=K1NAMES[s.k1]||s.k1;pill('#s_k1',s.k1!=='not connected'&&s.k1!=='off'&&s.k1!=='feeder not selected',PN+L('：',': ')+k1+(s.k1_toolhead?L('・感測器有料',' · sensor sees filament'):''));
    const sk=JSON.stringify(s.sensors||{});
    if(sk!==sensorsKey&&document.activeElement!==$('#cfg').sensor){sensorsKey=sk;sensors=s.sensors||{};fillSensors()}
    const fb=$('#freebtn');fb.textContent=s.free?L('夾住齒輪','Grip gear'):L('放開齒輪','Release gear');fb.dataset.cmd=s.free?'grip':'free';
    fb.className=s.free?'orange':'';fb.disabled=!!s.macro_link_motion_locked||(!s.free&&!s.can_free);
    const sb=$('#statebtn'),recover=s.state==='ERROR'||s.state==='STUCK!',resume=s.state==='STAGED',preload=s.state==='PUSH IN';
    sb.dataset.cmd=recover?'recover':resume?'ready':preload?'preload':'stage';
    sb.textContent=recover?L('解除警報','Recover feeder'):resume?L('恢復緩衝補料','Resume buffer')
      :preload?L('重試預載','Retry preload'):L('暫停緩衝補料','Stage feeder');
    sb.disabled=!s.driver||(!!s.moving&&s.state!=='FOLLOW')||!!s.test||!!s.menu||!!s.k1_printing||
      (!recover&&(!!s.macro_link_motion_locked||s.k1==='paused'||s.k1==='USB: paused'||
        (resume?!s.can_resume_buffer:preload?!(s.in1||s.in2):!['READY','FREE','FOLLOW'].includes(s.state))));
    document.querySelectorAll('.lockable').forEach(b=>b.disabled=!!s.macro_link_motion_locked||!!s.locked);
    showTests(s);
    $('#lockmsg').textContent=P(s.macro_link_motion_locked?L('Klipper 尚未選取本機：網頁進退料已鎖定（停止仍可使用）','Klipper has not selected this feeder. Web motion controls are locked. Stop still works.')
      :s.lock_offline?L('%P 連線中斷（最後狀態：列印中）：進退料維持鎖定，%P 回報沒在列印才解鎖（停止仍可使用）',
        '%P link lost (last state: printing): moves stay locked until %P reports it is not printing (Stop still works)')
      :s.locked?L('%P 列印中：進退料操作已鎖定（停止仍可使用）','%P is printing: feed and retract are locked (Stop still works)'):'');
    const sep=L('・',' · ');
    const unloadSig=s.free?L({marker:'M117 放開',retract:'回抽判定 放開',manual:'手動 放開'},{marker:'M117 release',retract:'released (retraction)',manual:'released by hand'})[s.free_src]
      :(s.k1_pbf_mode===2?L('M117 同步','M117 follow'):(s.k1_pbf_display||s.k1_pbf_macro?L('待命','idle'):L('無法讀取','unreadable')));
    $('#info').textContent=(s.moving?L('馬達運轉中','motor running')+sep:'')
      +L(`本次移動 ${s.move_mm}mm・壓力 L${s.pressure}（${s.current_ma}mA）・位置 ${s.pos}mm・退料訊號 `,
         `last move ${s.move_mm} mm · pressure L${s.pressure} (${s.current_ma} mA) · position ${s.pos} mm · unload signal `)+unloadSig
      +(s.topup_block_s?sep+L(`輔助進料保護 ${s.topup_block_s}s`,`refill guard ${s.topup_block_s} s`):'')
      +(s.refill?sep+(s.refill===2?L('續料：推新料進擠出機中','refill: pushing the new filament into the extruder')
                                  :L('續料：等接頭到擠出機','refill: waiting for the joint to reach the extruder')):'')
      +(s.nofeed_used>=30?sep+L(`已擠出 ${s.nofeed_used}mm 沒輔助進料`,`${s.nofeed_used} mm extruded without a refill`):'')
      +(s.state==='STANDBY'?sep+L(`${PN} 加熱、列印或按任一鍵就會喚醒`,`${PN} heating, printing or any key wakes it`)
        :s.standby_in_s>=0?sep+L(`${mmss(s.standby_in_s)} 後省電待機`,`standby in ${mmss(s.standby_in_s)}`):'')
      +sep+`WiFi ${s.wifi_mode} ${s.ip}${s.rssi?L('（'+s.rssi+' dBm）',' ('+s.rssi+' dBm)'):''}`;
    if(s.stats){const t=s.stats;$('#stats').innerHTML=L(
      `送出 <b>${t.fed_m}</b> m・退回 <b>${t.pulled_m}</b> m・輔助進料 <b>${t.top_ups}</b> 次<br>`+
      `卡料警報 <b>${t.stuck_alarms}</b>・退料卡住 <b>${t.unload_jams}</b>・UART 干擾 <b>${t.uart_hiccups}</b>・通電 <b>${t.powered_h}</b> 小時`,
      `Fed <b>${t.fed_m}</b> m · retracted <b>${t.pulled_m}</b> m · <b>${t.top_ups}</b> ${t.top_ups===1?"refill":"refills"}<br>`+
      `Jam alarms <b>${t.stuck_alarms}</b> · unload jams <b>${t.unload_jams}</b> · UART glitches <b>${t.uart_hiccups}</b> · powered <b>${t.powered_h}</b> h`)+
      (t.stored?'':'<br><span style="color:var(--warn)">'+L('無法寫入 flash，只計算本次開機','Cannot write to flash: counting this boot only')+'</span>')}
  }catch(e){$('#msg').textContent=L('連線中斷，重試中…','Connection lost, retrying…')}
}
const TKIND=L({full:'綜合測試',buffer:'緩衝量測試',pressure:'壓力測試'},{full:'Full test',buffer:'Buffer travel test',pressure:'Pressure test'});
const TCODE=EN?{cancelled:'Stopped',no_power:'No 24 V motor power',no_filament:'No filament in the feeder: insert it and load it to %P first',
busy:'The feeder is busy: wait until it is READY again',k1_link:'Cannot reach %P: check the address and port in the settings',k1_printing:'Not while %P is printing or paused',
k1_empty:"%P's filament sensor sees no filament: load the filament to the %P extruder first",stopped:'The test was interrupted (error or motor power lost)',
drain_failed:'Could not bring the buffer home: check whether the carriage is stuck',
never_left_home:'Fed 30 mm and the carriage never moved: the %P extruder may not grip the filament, or the tube is not connected',
no_end:'Could not find the end of the travel: the comb sensor may give no signal',inconsistent:'The two measurements differ too much: fix the tube in place and test again',
short_travel:'Travel too short: check that the PTFE tube is not too short or bent too tightly',
park_weak:'The current pressure level cannot push to the new parking position: run the pressure test next (or use the full test)',
push_failed:'No pressure level could push the carriage: check the path for a jam',
hold_failed:'The holding current cannot hold against the printer: check that the gear grips the filament',heat_failed:'The nozzle did not reach the set temperature'}
:{cancelled:'已中止',no_power:'馬達沒有 24V 電源',no_filament:'喂竹器沒有耗材：先插料並送到 %P',
busy:'喂竹器正在動作，等它回到待命再按',k1_link:'連不到 %P：檢查設定裡的位址和連接埠',k1_printing:'%P 列印中或暫停中不能測試',
k1_empty:'%P 的耗材感測器沒有料：先把耗材送到 %P 擠出機',stopped:'測試被中斷（錯誤或馬達斷電）',
drain_failed:'無法把緩衝退回原位：檢查活動件是否卡住',
never_left_home:'送了 30mm 活動件都沒被撐開：耗材可能沒被 %P 擠出機夾住，或管子沒接好',
no_end:'找不到行程終點：梳齒感測器可能沒有訊號',inconsistent:'兩次量測差太多：把管子固定好再測一次',
short_travel:'行程太短：檢查鐵氟龍管是否太短或彎得太急',
park_weak:'目前的壓力級別推不到新的停駐位置，請接著跑壓力測試（或直接用綜合測試）',
push_failed:'所有壓力級別都推不動活動件：檢查路徑是否卡住',
hold_failed:'待機電流擋不住印表機的拉力：檢查齒輪是否咬緊耗材',heat_failed:'噴頭沒有加熱到設定溫度'};
let resSeq=-1;
function showTests(s){
  document.querySelectorAll('button.test').forEach(b=>{
    const run=s.test===b.dataset.kind;b.classList.toggle('run',run);
    b.querySelector('b').textContent=(run?L('中止','Stop: '):'')+TKIND[b.dataset.kind];
    if(s.test&&!run)b.disabled=true;
  });
  $('#tprog').textContent=s.test?TKIND[s.test]+L('進行中：',' running: ')+s.msg:'';
  const r=s.result;if(!r||!r.kind||!r.seq){$('#tres').innerHTML='';return}
  if(resSeq>=0&&r.seq!==resSeq)loadCfg();  // the test saved new settings
  resSeq=r.seq;
  const lines=[];
  const keep=(r.travel_mm-r.overfeed).toFixed(1),each=(r.home_mm+r.overfeed).toFixed(0);
  if(r.travel_mm>0)lines.push(L(`活動件行程 <b>${r.travel_mm}</b>mm（離開原位前 ${r.home_mm}mm）→ 停駐量 ${r.overfeed_old} → <b>${r.overfeed}</b>mm，`+
    `外側保留 ${keep}mm 吸收回抽，每次輔助進料約 ${each}mm`,
    `Carriage travel <b>${r.travel_mm}</b> mm (${r.home_mm} mm before leaving home) → parking ${r.overfeed_old} → <b>${r.overfeed}</b> mm, `+
    `${keep} mm left outside for retractions, about ${each} mm per refill`));
  if(r.pressure)lines.push(L(`壓力級別 <b>L${r.pressure}</b>（${r.pressure_ma}mA）`,`Pressure level <b>L${r.pressure}</b> (${r.pressure_ma} mA)`)
    +(r.hold_ma?L(`・待機夾持 <b>${r.hold_ma}</b>mA`,` · holding <b>${r.hold_ma}</b> mA`):''));
  if(r.idle_release_fixed)lines.push(L('已關閉「空閒時放鬆馬達」：緩衝要齒輪夾住才會運作',
    'Turned off “Release motor when idle”: the buffer only works with the gear gripping'));
  const why=P(TCODE[r.code]||r.code);
  let head=r.ok?`<span class="res-ok">✓ ${TKIND[r.kind]}${L('通過',' passed')}</span>`
    :`<span class="res-bad">✗ ${TKIND[r.kind]}${L('未通過：',' failed: ')}${why}</span>`;
  if(r.ok&&r.code)lines.push(`<span class="res-bad">${L('注意：','Note: ')}${why}</span>`);
  $('#tres').innerHTML=head+(lines.length?'<br>'+lines.join('<br>'):'')+`<div class="mut">${r.detail.replace(/</g,'&lt;')}</div>`;
}
document.querySelectorAll('button.test').forEach(b=>b.onclick=async()=>{
  if(!b.classList.contains('run')&&!confirm(P(L('開始'+TKIND[b.dataset.kind]+'？耗材要已經送到 %P 擠出機，%P 不能在列印。',
    'Start the '+TKIND[b.dataset.kind].toLowerCase()+'? The filament must already be at the %P extruder, and %P must not be printing.'))))return;
  try{await post('/api/action',{cmd:b.dataset.test});}catch(e){actMsg(L('送出失敗：連線中斷','Not sent: connection lost'))}
  refresh();
});
let seq=0;
async function pollLog(){
  try{
    const r=await get('/api/log?since='+seq);seq=r.next;
    if(!r.lines.length)return;
    const pre=$('#log');const atEnd=pre.scrollTop+pre.clientHeight>=pre.scrollHeight-20;
    let t=pre.textContent+r.lines.join('\n')+'\n';const rows=t.split('\n');
    if(rows.length>500)t=rows.slice(-500).join('\n');
    pre.textContent=t;if(atEnd)pre.scrollTop=pre.scrollHeight;
  }catch(e){}
}
let actTimer;
function actMsg(t){$('#actmsg').textContent=t;clearTimeout(actTimer);actTimer=setTimeout(()=>$('#actmsg').textContent='',2500)}
document.querySelectorAll('[data-cmd]').forEach(b=>b.onclick=async()=>{
  if(b.dataset.confirm&&!confirm(b.dataset.confirm))return;
  try{const r=await post('/api/action',{cmd:b.dataset.cmd,mm:b.dataset.mm||0});actMsg(r.reason||((r.ok?L('已送出：','Sent: '):L('失敗：','Failed: '))+b.textContent))}
  catch(e){actMsg(L('送出失敗：連線中斷','Not sent: connection lost'))}
  refresh();
});
const lvl=i=>{const ma=250+(i-1)*50;return L(`L${i}（${ma}mA）`,`L${i} (${ma} mA)`)};
function fillLevels(sel,zero){
  sel.innerHTML='';if(zero)sel.add(new Option(zero,0));
  for(let i=1;i<=10;i++)sel.add(new Option(lvl(i),i));
}
// Sensor choices come from the printer (status "sensors"); "" = pick automatically.
let sensors={},sensorsKey='';
function fillSensors(cur){
  const sel=$('#cfg').sensor,found=sensors.found||[];let keep=cur!==undefined?cur:sel.value;
  if(keep.includes(' '))keep=keep.slice(keep.indexOf(' ')+1);  // "filament_switch_sensor x" -> "x"
  sel.innerHTML='';
  sel.add(new Option(L('自動','Auto')+(sensors.active?L('（目前：'+sensors.active+'）',' (now: '+sensors.active+')'):L('（沒找到感測器）',' (no sensor found)')),''));
  found.forEach(n=>sel.add(new Option(n,n)));
  if(keep&&keep!=='none'&&!found.includes(keep))sel.add(new Option(keep+L('（印表機沒有這個）',' (not on the printer)'),keep));
  sel.add(new Option(L('不使用感測器','No sensor'),'none'));
  sel.value=keep;
}
async function loadCfg(){
  const c=await get('/api/settings');const f=$('#cfg');
  if(c.english!==undefined&&!!c.english!==EN){setLang(!!c.english);return}  // the device setting wins
  fillLevels(f.pressure);fillLevels(f.move_level,L('同壓力級別','Same as pressure level'));fillSensors(c.sensor||'');
  PN=c.printer_name||'Printer';applyName();
  for(const el of f.elements){if(!el.name||el.name==='sensor'||el.name==='api_key')continue;if(el.type==='checkbox')el.checked=!!c[el.name];else el.value=c[el.name]}
  // The key is never sent back: show only whether one is stored.
  f.api_key.value='';f.api_key.placeholder=c.api_key_set?L('已設定','stored'):L('未設定','not set');$('#keyrow').hidden=!c.api_key_set;
  $('#wifi').ssid.value=c.wifi_ssid||'';
  const hotspot=$('#hotspot');
  hotspot.hotspot_ssid.value=c.hotspot_ssid||'';
  hotspot.hotspot_password.value='';
  hotspot.hotspot_password.placeholder=c.hotspot_password_set?L('已設定','Stored'):L('使用預設密碼','Using Default');
  hotspot.disable_hotspot_on_sta.checked=!!c.disable_hotspot_on_sta;
  hotspot.disable_wifi_on_usb.checked=!!c.disable_wifi_on_usb;
  $('#hotspot-clear').hidden=!c.hotspot_password_set;
  $('#load_mm').value=c.load_mm;$('#unload_mm').value=c.unload_mm;
}
// Hold buttons: the feeder stops by itself if the keep-alive stops arriving (e.g. WiFi drops).
function holdButton(id,dir){
  const b=$(id);let t=null;
  const send=()=>post('/api/action',{cmd:'hold',dir}).catch(()=>{});
  const start=e=>{e.preventDefault();if(t)return;if(b.setPointerCapture)b.setPointerCapture(e.pointerId);
    b.classList.add('active');send();t=setInterval(send,250);actMsg(b.textContent+L('中…','…'))};
  const stop=()=>{if(!t)return;clearInterval(t);t=null;b.classList.remove('active');
    post('/api/action',{cmd:'hold_stop'}).then(refresh).catch(()=>{});actMsg(L('已放開','Released'))};
  b.addEventListener('pointerdown',start);
  ['pointerup','pointercancel','lostpointercapture'].forEach(ev=>b.addEventListener(ev,stop));
  b.addEventListener('contextmenu',e=>e.preventDefault());
}
holdButton('#hold_feed','feed');holdButton('#hold_back','retract');
document.addEventListener('visibilitychange',()=>{if(document.hidden)post('/api/action',{cmd:'hold_stop'}).catch(()=>{})});
async function distAction(cmd,input,label){
  const mm=$(input).value;
  try{const r=await post('/api/action',{cmd,mm});actMsg((r.ok?L('已送出：','Sent: '):L('失敗：','Failed: '))+label+' '+mm+'mm')}
  catch(e){actMsg(L('送出失敗：連線中斷','Not sent: connection lost'))}
  refresh();
}
const saveFailed=e=>L('儲存失敗：','Not saved: ')+e.message;
$('#dist_feed').onclick=()=>distAction('feed_dist','#load_mm',L('距離進料','Feed distance'));
$('#dist_back').onclick=()=>distAction('unload_dist','#unload_mm',L('距離退料','Retract distance'));
$('#cfg').pressure.onchange=()=>post('/api/settings',{pressure:$('#cfg').pressure.value}).then(()=>{
  actMsg(L('壓力級別已套用 L','Pressure level set to L')+$('#cfg').pressure.value);cfgMsg(L('壓力級別已套用','Pressure level applied'));refresh()}).catch(e=>cfgMsg(saveFailed(e)));
$('#cfg').move_level.onchange=()=>post('/api/settings',{move_level:$('#cfg').move_level.value})
  .then(()=>cfgMsg(L('進退料電流級別已套用','Load/unload current level applied'))).catch(e=>cfgMsg(saveFailed(e)));
$('#keyclr').onclick=async()=>{if(!confirm(L('清除 API key？','Clear the API key?')))return;
  try{await post('/api/settings',{api_key:''});cfgMsg(L('API key 已清除','API key cleared'));loadCfg()}catch(e){cfgMsg(saveFailed(e))}};
function cfgMsg(t){$('#cfgmsg').textContent=t;setTimeout(()=>$('#cfgmsg').textContent='',2000)}
// A "?" only next to the settings that are easy to get wrong. One shared box opens under the row.
const HELP=EN?{
pressure:'Motor current for pushing during refills (L1 = 250 mA, +50 mA per level). Too low and the carriage is not pushed out, which shows up as false jam alarms; too high only makes the motor warmer. Let the pressure test choose it. Applies <b>immediately</b>.',
move_level:'Current for loading, unloading and manual moves. These drag the filament through the whole tube and need far more force than a refill; with “Same as pressure level” and a low pressure level, long moves tend to slip. Keeping L8 is recommended.',
hold_ma:'Current that holds the filament while the gear stands still. Too low and %P pulls the filament straight through the gear, so the buffer never reacts; too high and the motor runs warmer all print long. The pressure test finds the lowest value and adds a margin; it never exceeds the run current.',
overfeed_mm:'How much more is fed after the carriage moves out, which decides where the buffer normally parks within its travel. More means more stock and fewer refills; but too close to the end of the travel leaves no room for %P’s retractions, and the pull lands on the tube fitting at the extruder. The buffer travel test sets it (travel minus 5 mm).',
stuck_mm:'If a refill feeds this much and the carriage is still home (not pushed out), it is a jam and the alarm goes off. Too small gives false alarms; too large means that if the tube comes off the extruder fitting, more filament is pushed into the loose tube.',
idle_release:'When ticked, the gear spins freely whenever the feeder stops, so %P pulls filament from the spool straight through the gear and the buffer does nothing. <b>Leave it off to use the buffer.</b> To save power, use “Standby” below: it only lets go when %P certainly needs no filament.',
invert_dir:'Tick it only after changing the motor or its wiring, when feeding runs backwards. Ticked by mistake, every load, unload and refill runs the wrong way.',
steps_mm:'Motor steps per 1 mm of filament; every distance is converted with it. Measured at about 250–261; do not change it without measuring.',
api_key:'<b>Leave it empty</b> normally. Enter the Moonraker API key only when the status shows “refused (needs API key)”. A wrong key makes Moonraker refuse a connection that worked before. Saving it empty keeps the stored key.',
sensor:'The switch sensor that tells whether the filament has reached the %P extruder. It drives “Stop loading at the extruder” and, when not printing, the rule “no refills while the extruder is empty”. Pick the one at the toolhead or extruder; a runout sensor next to the spool gives wrong answers. “Auto” prefers sensors named toolhead, extruder and the like.',
nofeed_mm:'While printing, if %P extrudes this much and the feeder never tops up, it alarms like a jam (pausing and notifying as set). It means the filament is not coming through the feeder: the extruder slips, a refill did not join, or the carriage sensor is broken. Set 0 when you print without the buffer on purpose.',
extruder_extra_mm:'With “Stop loading at the extruder” on, the feeder feeds this much more after the sensor sees the filament, and the load distance becomes a limit. About 10 mm when the sensor sits at the extruder; for a sensor far from it (next to the spool, say) enter that tube length.',
lock_move_distance:'Unticked, a load that reaches the sensor recalibrates “Feed distance”, and full unloads learn their length. The full-unload limit is at least “Retract distance”. Ticked, only the two distances under Controls are used, and a full unload is limited by “Retract distance”. Tick it once the distances are right and should stay that way.',
stop_unload_at_in2:'Experimental filament capture: stop the feeder motor immediately when IN2 changes to empty during an unload. Unticked keeps the original behaviour, which retracts 15 mm farther so the filament clears the gear completely.',
feed_distance_from_hub_main:'If a local or fresh virtual Hub Main starts empty and detects filament before the feed finishes, reset the distance counter once and feed the requested distance from there. If Hub Main starts occupied, never triggers, or becomes unavailable before the trigger, use the original distance. The extruder stop still applies.',
stop_unload_at_hub_main:'Arms if a local or fresh virtual Hub Main sees filament at the start of the unload. When Hub Main clears, retract the extra distance below, then stop. If the hub becomes unavailable before it clears, return to normal unload behavior. With Stop at IN2 also armed, IN2 clearing before or together with Hub Main stops the motor with an error. Once Hub Main has cleared, IN2 can end the extra retraction early.',
hub_main_unload_extra_mm:'Maximum extra retraction after Hub Main clears (0–1000 mm, default 80 mm). Set 0 to halt immediately. This distance replaces any remaining unload distance when Hub Main clears. An armed IN2 stop can end this extra move early.',
moonraker_poll_interval_ms:'Delay between normal Moonraker checks (50–1000 ms, default 250 ms). The delay starts after the current requests finish.',
moonraker_post_retry_ms:'Minimum wait after a failed PBF_SET sensors or info update before retrying that update if still needed (100–60000 ms, default 2000 ms).',
moonraker_post_timeout_ms:'How long a PBF_SET sensors or info POST waits for response data (100–5000 ms, default 1000 ms). A slow response can delay the next Moonraker check.',
macro_link_enabled:'Send this feeder’s address, action state, and sensor readings through <code>PBF_SET</code>. Selection enables printer-driven feeding, web motion controls, and printer commands. Insertion preload and the physical buttons work while unselected. Requires the Moonraker printer link.',
macro_link_name:'Use a unique name for each feeder on this printer. For example, <code>primary</code> uses <code>primary_sensors</code> and <code>primary_info</code> in <code>_PBF_STATUS</code>. The default is <code>pbf</code>.',
remote_hub_address:'Enter the IPv4 address of the feeder with the physical hub. This feeder reads it directly when no physical hub is attached here. Leave blank to use the shared Klipper readings when Macro Link is enabled.',
free_on_unload:'When the unload G-code sends <code>M117 PBF:FREE</code>, the motor is switched off and the gear spins freely, so %P pulls the filament out for tip forming; a bare <code>M117</code> at the end of the G-code grips again. Without that line in the unload G-code this never happens.',
free_on_retract:'Fallback when there is no M117 marker (an unload from the %P touch screen, for example): while %P is not printing and its retractions add up to more than the length below, it counts as an unload and the gear is released. PAUSE retracts only about 3 mm, so it does not trigger this.'}:{
pressure:'輔助進料時推料的馬達電流（L1＝250mA，每級加 50mA）。太低推不開緩衝活動件，會誤報卡料；太高只是馬達比較熱。建議用「壓力測試」決定。改了<b>立即套用</b>。',
move_level:'上料、退料、手動進退用的電流。這些動作要拖動整條管子裡的耗材，需要的力氣比輔助進料大很多；選「同壓力級別」而壓力級別又很低時，長距離進退料容易打滑。建議維持 L8。',
hold_ma:'齒輪停著時夾住耗材的電流。太低時 %P 會直接把料從齒輪拉過去，緩衝不會動作；太高則整場列印馬達都比較熱。壓力測試會找出最低值再加餘裕；不會超過運轉電流。',
overfeed_mm:'活動件被撐開後再多送的量，決定緩衝平常停在行程的哪裡。越大存料越多、輔助進料次數越少；但太接近行程盡頭就沒有空間吸收 %P 的回抽，拉力會落在擠出機的管子卡扣上。用「緩衝量測試」自動設定（行程減 5mm）。',
stuck_mm:'輔助進料送了這麼多，活動件還在原位（沒被撐開）就判定卡料並警報。太小容易誤報；太大時，萬一管子從擠出機卡扣脫出，會往鬆掉的管子裡推更多料。',
idle_release:'勾選後喂竹器一停下就讓齒輪空轉，%P 會直接從料捲拉料穿過齒輪，緩衝完全不會動作。<b>要用緩衝就不要勾。</b>想省電請用下面的「省電待機」，它只在 %P 確定不會用料時才放開。',
invert_dir:'只有換過馬達或接線、進料變成退料時才勾。勾錯的話所有進退料和輔助進料都會反向。',
steps_mm:'馬達轉幾步等於送 1mm 耗材，所有距離都靠它換算。實測約 250～261；沒有實際量過就不要改。',
api_key:'平常<b>留空</b>。只有狀態列顯示「被拒絕（要 API key）」時才填 Moonraker 的 API key。填錯的 key 會讓原本連得上的連線也被拒絕。留空儲存＝不變。',
sensor:'用來判斷耗材有沒有到 %P 擠出機的開關式感測器，影響「進料到擠出機自動停」，以及沒在列印時「擠出機沒料就不輔助進料」的判斷。要選噴頭／擠出機上的那顆，選到料架旁的斷料感測器會判斷錯誤。「自動」會優先挑名稱含 toolhead、extruder 等字的感測器。',
nofeed_mm:'列印中 %P 擠出了這麼多，喂竹器卻一次都沒輔助進料，就當成卡料警報（依設定暫停列印並推播）。代表料不是從喂竹器來的：擠出機打滑、續料沒接上、或活動件感測器壞了。刻意不經過緩衝列印時設 0。',
extruder_extra_mm:'「進料到擠出機自動停」開著時，感測器偵測到料後再送這麼多才停，原本的進料距離變成上限。感測器就在擠出機上時約 10mm；感測器離擠出機比較遠（例如裝在料架旁）就填那段管長。',
lock_move_distance:'不勾時，進料碰到感測器會自動校準「距離進料」，完整退料也會學習退料長度。完整退料的上限至少為「距離退料」。勾選後只用操作區填的兩個距離，「退到無料」的上限也直接用「距離退料」。距離量好、不想再被自動改寫時才勾。',
stop_unload_at_in2:'實驗性保留耗材：退料時 IN2 變成無料就立刻停止馬達。不勾選時維持原本行為，繼續退 15mm，讓耗材完全退出齒輪。',
feed_distance_from_hub_main:'開始進料時，本機或仍有效的虛擬 Hub Main 若為無料，且在進料完成前偵測到料，就將距離計數歸零一次，從該處重新送出設定距離。開始時已有料、未觸發或觸發前讀值失效時，使用原本的距離。擠出機感測器仍可停止進料。',
stop_unload_at_hub_main:'開始退料時，本機或仍有效的虛擬 Hub Main 必須有料才啟用。Hub Main 變成無料後，再退下方設定的距離。若變成無料前讀值失效，恢復一般退料。若 IN2 停止功能也已啟用，IN2 比 Hub Main 先變無料或同時變無料會停機報錯。Hub Main 已變無料後，IN2 可提前停止額外退料。',
hub_main_unload_extra_mm:'Hub Main 變成無料後最多再退的距離（0–1000 mm，預設 80 mm）。設為 0 立即停止。Hub Main 變成無料時，剩餘退料距離改用此設定。已啟用的 IN2 停止功能可提前停止額外退料。',
moonraker_poll_interval_ms:'一般 Moonraker 查詢之間的等待時間（50–1000 ms，預設 250 ms）。目前的請求完成後才開始計時。',
moonraker_post_retry_ms:'PBF_SET 感測器或狀態回報失敗後，若仍需要更新，再次嘗試前的最短等待時間（100–60000 ms，預設 2000 ms）。',
moonraker_post_timeout_ms:'PBF_SET 感測器或狀態回報等待回應資料的時間（100–5000 ms，預設 1000 ms）。回應緩慢時，可能會延後下一次 Moonraker 查詢。',
macro_link_enabled:'透過 <code>PBF_SET</code> 回報供料器的位址、動作狀態和感測器讀數。Klipper 選取本機後，才會啟用印表機驅動的進料、網頁動作控制和印表機指令。未選取時仍可插料預送及使用實體按鍵。須啟用 Moonraker 印表機連線。',
macro_link_name:'同一台印表機上的每台供料器請使用不同名稱。例如 <code>primary</code> 使用 <code>_PBF_STATUS</code> 的 <code>primary_sensors</code> 和 <code>primary_info</code>。預設為 <code>pbf</code>。',
remote_hub_address:'輸入接有實體 Hub 的供料器 IPv4 位址。本機未接實體 Hub 時會直接讀取該供料器。留空時，若已啟用 Klipper 巨集連結，則使用 Klipper 的共享讀值。',
free_on_unload:'退料 G-code 送出 <code>M117 PBF:FREE</code> 時，馬達斷電讓齒輪空轉，%P 自己把料抽出來做尖端成形；G-code 結尾送 <code>M117</code> 清掉就夾回來。退料 G-code 裡沒有這行就不會觸發。',
free_on_retract:'沒有 M117 訊號時（例如用 %P 觸控螢幕退料）的備援：%P 沒在列印、累計回抽超過下面設定的長度，就當成退料並放開齒輪。PAUSE 只回抽約 3mm，不會誤觸發。'};
{const box=document.createElement('div');box.className='help';box.id='helpbox';let open=null;
  for(const[name,text]of Object.entries(HELP)){
    const el=$('#cfg').elements[name],lab=el&&el.closest('label');if(!lab)continue;
    el.id=el.id||'f_'+name;lab.htmlFor=el.id;  // else the label would point at the "?" button
    const b=document.createElement('button');b.type='button';b.className='q';b.textContent='?';
    b.setAttribute('aria-label',L('說明','Help'));b.setAttribute('aria-controls','helpbox');b.setAttribute('aria-expanded','false');
    b.onclick=()=>{
      if(open)open.setAttribute('aria-expanded','false');
      if(open===b){open=null;box.remove();return}
      open=b;b.setAttribute('aria-expanded','true');box.innerHTML=P(text);lab.after(box);
    };
    const t=document.createElement('span');lab.prepend(t);t.append(t.nextSibling,b);  // "?" right after the text
  }}
function setLog(open){
  const p=$('#log'),b=$('#logbtn');p.hidden=!open;b.textContent=open?L('摺疊記錄 ▴','Hide log ▴'):L('展開記錄 ▾','Show log ▾');
  b.setAttribute('aria-expanded',open);if(open)p.scrollTop=p.scrollHeight;
  try{localStorage.setItem('pbf_log_open',open?'1':'0')}catch(e){}
}
$('#logbtn').onclick=()=>setLog($('#log').hidden);
{let open=false;try{open=localStorage.getItem('pbf_log_open')==='1'}catch(e){}setLog(open)}
$('#load_mm').onchange=()=>post('/api/settings',{load_mm:$('#load_mm').value}).then(()=>actMsg(L('進料距離已儲存','Feed distance saved'))).catch(e=>actMsg(saveFailed(e)));
$('#unload_mm').onchange=()=>post('/api/settings',{unload_mm:$('#unload_mm').value}).then(()=>actMsg(L('退料距離已儲存','Retract distance saved'))).catch(e=>actMsg(saveFailed(e)));
$('#cfg').onsubmit=async e=>{
  e.preventDefault();const b={};
  for(const el of e.target.elements){if(!el.name)continue;b[el.name]=el.type==='checkbox'?(el.checked?1:0):el.value}
  if(!b.api_key)delete b.api_key;  // empty = keep the stored key
  try{await post('/api/settings',b);cfgMsg(L('已儲存','Saved'));loadCfg();refresh()}catch(e){cfgMsg(saveFailed(e))}
};
$('#wifi').onsubmit=async e=>{
  e.preventDefault();if(!confirm(L('儲存 WiFi 設定並重新開機？','Save the WiFi settings and restart?')))return;
  await post('/api/wifi',{ssid:e.target.ssid.value,pass:e.target.pass.value});$('#msg').textContent=L('重新開機中…','Restarting…');
};
async function saveHotspot(changes){
  const msg=$('#hotspot-msg');
  try{
    await post('/api/settings',changes);
    msg.textContent=L('已儲存。名稱和密碼在熱點下次啟動時生效。','Saved. The name and password apply the next time the hotspot starts.');
    await loadCfg();
  }catch(e){msg.textContent=saveFailed(e)}
}
$('#hotspot').onsubmit=async e=>{
  e.preventDefault();const f=e.target;
  const changes={hotspot_ssid:f.hotspot_ssid.value,
    disable_hotspot_on_sta:f.disable_hotspot_on_sta.checked?1:0,
    disable_wifi_on_usb:f.disable_wifi_on_usb.checked?1:0};
  if(f.hotspot_password.value)changes.hotspot_password=f.hotspot_password.value;
  await saveHotspot(changes);
};
$('#hotspot-clear').onclick=()=>{
  if(confirm(L('恢復預設熱點密碼？','Restore the default hotspot password?')))saveHotspot({hotspot_password:''});
};
$('#fwbtn').onclick=()=>{
  const f=$('#fwfile').files[0];if(!f)return;if(!confirm(L('上傳 '+f.name+' 並重新開機？','Upload '+f.name+' and restart?')))return;
  const x=new XMLHttpRequest();
  x.upload.onprogress=e=>$('#fwmsg').textContent=L('上傳中 ','Uploading ')+Math.round(e.loaded/e.total*100)+'%';
  x.onload=()=>$('#fwmsg').textContent=x.responseText==='OK'?L('完成，重新開機中…','Done, restarting…'):L('失敗：','Failed: ')+x.responseText;
  x.onerror=()=>$('#fwmsg').textContent=L('上傳失敗','Upload failed');
  const d=new FormData();d.append('firmware',f);x.open('POST','/update');x.send(d);
};
loadCfg();refresh();pollLog();setInterval(refresh,700);setInterval(pollLog,1000);
</script></body></html>)HTML";
