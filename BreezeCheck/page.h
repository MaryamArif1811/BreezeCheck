// BreezeCheck WiFi setup page - kept in its own file so Arduino IDE doesn't
// mistake the JavaScript inside it for C++ code.
// (The main BreezeCheck page is the website on GitHub Pages.)
#pragma once
#include <Arduino.h>

// ======================================================================
//  WiFi setup page (shown on the "BreezeCheck-Setup" WiFi)
// ======================================================================

const char WIFI_PAGE_HTML[] PROGMEM = R"rawliteral(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>BreezeCheck WiFi setup</title>
<style>
  * { box-sizing: border-box; }
  html, body { margin: 0; background: #FFFFFF; }
  body { font-family: Corbel, "Segoe UI", Candara, sans-serif; color: #160694; }
  header { width: 100%; background: #160694; height: 96px; display: flex; align-items: center; justify-content: center; }
  header h1 { margin: 0; color: #FFFFFF; font-family: Corbel, "Segoe UI", sans-serif; font-weight: bold; font-size: 2.6rem; }
  .emoji { font-family: "Segoe UI Emoji", "Apple Color Emoji", "Noto Color Emoji", sans-serif; font-weight: normal; }
  main { display: flex; justify-content: center; padding: 40px 16px 60px; }
  .box { --c: #160694; width: min(560px, 92vw); min-height: 440px; background: #FFFFFF; color: var(--c);
         border: 4px solid var(--c); border-radius: 50px; overflow: hidden; display: flex; flex-direction: column;
         transition: background .4s, color .4s, border-color .4s; }
  .box.done { --c: #36731f; background: #d7faca; }
  .box.bad  { --c: #c00000; }
  .label { padding: 14px 34px 10px; font-size: 1.15rem; border-bottom: 4px solid var(--c); }
  .body { padding: 18px 34px 10px; font-size: 1.15rem; line-height: 1.45; }
  .title { font-size: 1.45rem; margin-bottom: 10px; }
  .note { font-size: 1rem; opacity: .85; margin: 0 0 12px; }
  .corner { margin-top: auto; margin-left: auto; padding: 0 28px 22px; display: flex; flex-direction: column; align-items: flex-end; gap: 10px; }
  .corner svg { width: 72px; height: 72px; fill: none; stroke: var(--c); stroke-width: 2; stroke-linecap: round; stroke-linejoin: round; }
  button { font-family: Corbel, "Segoe UI", sans-serif; font-size: 1.05rem; background: #160694; color: #FFFFFF; border: none;
           border-radius: 50px; padding: 9px 22px; cursor: pointer; }
  .done button { background: #36731f; }
  button:disabled { opacity: .5; cursor: default; }
  input { font-family: Corbel, "Segoe UI", sans-serif; font-size: 1.15rem; color: var(--c); border: 3px solid var(--c);
          border-radius: 50px; padding: 8px 16px; background: #FFFFFF; outline: none; width: 100%; margin-bottom: 10px; }
  .net { display: flex; justify-content: space-between; align-items: center; gap: 10px; border: 3px solid var(--c);
         border-radius: 50px; padding: 8px 18px; margin-bottom: 8px; cursor: pointer; }
  .net.sel { background: #160694; color: #FFFFFF; }
  .net small { font-size: .9rem; white-space: nowrap; }
  .net span { overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
  #list { max-height: 250px; overflow-y: auto; margin-bottom: 10px; }
  .searching { display: flex; align-items: center; gap: 10px; }
  .spinner { width: 22px; height: 22px; border: 4px solid var(--c); border-top-color: transparent; border-radius: 50%; animation: spin .9s linear infinite; flex: none; }
  @keyframes spin { to { transform: rotate(360deg); } }
  a { color: inherit; }
  label.check { display: flex; align-items: center; gap: 8px; font-size: 1rem; margin-bottom: 10px; cursor: pointer; }
  label.check input { width: auto; margin: 0; }
  .white { background: #FFFFFF; color: #160694; border: 3px solid #160694; }
  .link { word-break: break-all; font-size: 15px; border: 3px solid var(--c); border-radius: 50px; padding: 8px 16px; }
  .link a { color: var(--c); }
  .row { display: flex; gap: 10px; justify-content: flex-end; }
  /* WiFi pop-up (same style as the website's "Add a device" pop-up) */
  .modal { position: fixed; inset: 0; z-index: 100; display: flex; align-items: center; justify-content: center; padding: 16px;
           background: rgba(255, 255, 255, .35); backdrop-filter: blur(8px); -webkit-backdrop-filter: blur(8px); }
  .modal[hidden] { display: none; }
  .modal .box { min-height: 300px; max-height: 92vh; animation: pop .5s ease-out; }
  .modal .body { overflow-y: auto; }
  .modal .row { padding: 0 28px 22px; }
  @keyframes pop { 0% { transform: scale(.9); opacity: 0; } 100% { transform: scale(1); opacity: 1; } }
</style>
</head>
<body>
<header><h1><span class="emoji">&#x2744;&#xFE0F;</span>BreezeCheck<span class="emoji">&#x2744;&#xFE0F;</span></h1></header>
<main>
  <section class="box" id="box">
    <div class="label">WiFi setup</div>
    <div class="body" id="content">
      <div class="title">Connect BreezeCheck to WiFi</div>
      <p class="note">Click <b>Choose WiFi</b> to see the WiFi networks around BreezeCheck.</p>
    </div>
    <div class="corner">
      <svg viewBox="0 0 64 64"><path d="M8 26a34 34 0 0 1 48 0"/><path d="M16 34a22 22 0 0 1 32 0"/><path d="M24 42a10 10 0 0 1 16 0"/><circle cx="32" cy="50" r="3"/></svg>
      <button id="open" onclick="openWifi()">Choose WiFi</button>
    </div>
  </section>
</main>

<div id="wifiModal" class="modal" hidden>
  <section class="box" id="mbox">
    <div class="label">Choose a WiFi</div>
    <div class="body">
      <p class="note">Pick the WiFi your laptop normally uses, then type its password.</p>
      <div id="list"></div>
      <div id="form" style="display:none">
        <input id="ssid" placeholder="WiFi name">
        <label class="check" id="needUserRow"><input type="checkbox" id="needUser" onchange="toggleUser()">This WiFi needs a username</label>
        <input id="user" placeholder="Username (e.g. your school login)" autocomplete="username" style="display:none">
        <input id="pass" type="password" placeholder="WiFi password" autocomplete="current-password">
      </div>
      <p class="note" id="msg"></p>
    </div>
    <div class="row">
      <button class="white" id="cancel" onclick="closeWifi()">Cancel</button>
      <button id="btn" onclick="connect()" disabled>Connect</button>
    </div>
  </section>
</div>
<script>
function openWifi() {
  document.getElementById("wifiModal").hidden = false;
  document.getElementById("form").style.display = "none";
  document.getElementById("msg").textContent = "";
  document.getElementById("mbox").className = "box";
  document.getElementById("btn").disabled = true;
  scan();
}
function closeWifi() { document.getElementById("wifiModal").hidden = true; }

function esc(s) { const d = document.createElement("div"); d.textContent = s; return d.innerHTML; }
function sleep(ms) { return new Promise(r => setTimeout(r, ms)); }

async function scan() {
  const list = document.getElementById("list");
  list.innerHTML = '<p class="searching"><span class="spinner"></span><span>Searching for WiFi networks...</span></p>';
  let nets = [];
  try { nets = await (await fetch("/api/wifi/scan")).json(); } catch (e) {}
  nets.sort((a, b) => b.rssi - a.rssi);
  list.innerHTML = "";
  const addRow = (label, info, onClick) => {
    const row = document.createElement("div"); row.className = "net";
    const a = document.createElement("span"); a.textContent = label; row.appendChild(a);
    if (info) { const b = document.createElement("small"); b.textContent = info; row.appendChild(b); }
    row.onclick = () => onClick(row);
    list.appendChild(row);
  };
  nets.forEach(n => addRow(n.ssid,
    (n.rssi > -55 ? "Strong" : n.rssi > -70 ? "Good" : "Weak") + (n.open ? " · open" : n.enterprise ? " · username 🔒" : " · 🔒"),
    row => pick(row, n)));
  addRow("Other / hidden network...", "", row => pick(row, { ssid: "", open: false, enterprise: false }));
  addRow("↻ Search again", "", () => scan());
}

function pick(row, n) {
  document.querySelectorAll(".net").forEach(r => r.classList.remove("sel"));
  row.classList.add("sel");
  document.getElementById("form").style.display = "block";
  const s = document.getElementById("ssid");
  s.value = n.ssid;
  s.style.display = n.ssid ? "none" : "block";
  document.getElementById("needUserRow").style.display = n.ssid ? "none" : "flex";
  document.getElementById("needUser").checked = !!n.enterprise;
  document.getElementById("user").value = "";
  document.getElementById("pass").value = "";
  document.getElementById("pass").style.display = n.open ? "none" : "block";
  toggleUser();
  document.getElementById("btn").disabled = false;
  (n.ssid ? (n.enterprise ? document.getElementById("user") : document.getElementById("pass")) : s).focus();
}
function toggleUser() {
  document.getElementById("user").style.display = document.getElementById("needUser").checked ? "block" : "none";
}

async function connect() {
  const ssid = document.getElementById("ssid").value.trim();
  const needUser = document.getElementById("needUser").checked;
  const user = needUser ? document.getElementById("user").value.trim() : "";
  const pass = document.getElementById("pass").value;
  const msg = document.getElementById("msg"), btn = document.getElementById("btn"), box = document.getElementById("mbox");
  if (!ssid) { msg.textContent = "Type the WiFi name."; return; }
  if (needUser && !user) { msg.textContent = "Type your username."; return; }
  box.className = "box";
  btn.disabled = true;
  msg.innerHTML = '<span class="searching"><span class="spinner"></span><span>Connecting to ' + esc(ssid) + '...</span></span>';
  try { await fetch("/api/wifi/save", { method: "POST", body: new URLSearchParams({ ssid: ssid, user: user, pass: pass }) }); } catch (e) {}
  const start = Date.now();
  let lost = 0;
  while (Date.now() - start < (user ? 45000 : 30000)) {
    await sleep(1000);
    let st;
    try { st = await (await fetch("/api/wifi/status")).json(); lost = 0; }
    catch (e) { if (++lost > 8) break; continue; }
    if (st.state === 2) { success(st); return; }
    if (st.state === 3) {
      box.className = "box bad";
      msg.textContent = "Couldn't connect to " + ssid + ". Check the " + (user ? "username and " : "") + "password and try again." +
        (user ? " Some school WiFi also blocks devices like BreezeCheck." : "");
      btn.disabled = false;
      return;
    }
  }
  msg.textContent = "Still not sure if it connected. Rejoin BreezeCheck-Setup and try again.";
  btn.disabled = false;
}

// Connected: BreezeCheck-Setup switches off, the laptop goes back to its
// normal WiFi, and this page opens BreezeCheck as soon as it can reach it.
function success(st) {
  closeWifi();
  const box = document.getElementById("box");
  box.className = "box done";
  const url = st.url;
  document.getElementById("content").innerHTML =
    '<div class="title">Connected to ' + esc(st.ssid) + '!</div>' +
    '<p>This is your BreezeCheck website link:</p>' +
    '<p class="link"><a href="' + url + '">' + esc(url) + '</a></p>' +
    '<p class="note"><b>Take a screenshot or write this link down</b> - you need it to open BreezeCheck again later.</p>' +
    '<p class="note">When you\'re ready, press <b>Done</b>. BreezeCheck-Setup then turns off and this device goes back to <b>' + esc(st.ssid) + '</b>.</p>';
  const btn = document.getElementById("open");
  btn.textContent = "Done";
  btn.onclick = () => finish(st);
}

// "Done": switch BreezeCheck-Setup off, then open the website once this
// device is back on its normal WiFi
async function finish(st) {
  const url = st.url;
  document.getElementById("open").style.display = "none";
  try { await fetch("/api/wifi/finish", { method: "POST" }); } catch (e) {}
  document.getElementById("content").innerHTML =
    '<div class="title">Connected to ' + esc(st.ssid) + '!</div>' +
    '<p>BreezeCheck-Setup is turning off. This device is going back to <b>' + esc(st.ssid) + '</b>.</p>' +
    '<p class="searching"><span class="spinner"></span><span id="wait">Opening the BreezeCheck website...</span></p>' +
    '<p class="note">If it doesn\'t open by itself, join <b>' + esc(st.ssid) + '</b> and open: <a href="' + url + '">' + esc(url) + '</a></p>';
  const start = Date.now();
  const tryOpen = async () => {
    const ctrl = new AbortController();
    const t = setTimeout(() => ctrl.abort(), 4000);
    try {
      await fetch(url.split("?")[0] + "?check=" + Date.now(), { mode: "no-cors", cache: "no-store", signal: ctrl.signal });
      clearTimeout(t);
      if (Date.now() - start > 8000) { window.location.href = url; return; }   // wait: BreezeCheck-Setup itself answers at first
    } catch (e) { clearTimeout(t); }
    if (Date.now() - start > 180000) { document.getElementById("wait").textContent = "Couldn't open it automatically - use the link below."; return; }
    setTimeout(tryOpen, 2000);
  };
  setTimeout(tryOpen, 3000);
}

openWifi();
</script>
</body>
</html>
)rawliteral";
