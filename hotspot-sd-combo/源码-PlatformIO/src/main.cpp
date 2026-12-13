/* ============================================================================
 *  ESP32 二合一：WiFi 中继(STA+AP+NAPT) + SD 卡网络读卡器
 *  实测硬件：ESP32-D0WD-V3 (WROOM-32) / 4MB Flash / CH340
 *  SD 卡槽 VSPI：SCK=18 MISO=19 MOSI=23 CS=5 （CYD 2432S028R）
 *
 *  功能：
 *    - STA 连上级路由上网，AP 放出热点，NAPT 把下行终端转发到上级；
 *    - AP 固定地址 192.168.3.1，连上热点即可打开本页面；
 *    - 网页既可配置要中继的上游 WiFi（扫描/保存/NVS 掉电记忆），
 *      也可浏览 / 上传 / 下载 / 删除 / 新建目录 / 格式化 SD 卡；
 *    - 同一地址提供 WebDAV 服务 http://192.168.3.1/webdav，可挂网络驱动器；
 *    - 存储兼容 FAT16 / FAT32 / exFAT（SdFat）。
 * ==========================================================================*/

#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <SPI.h>
#include <SdFat.h>
#include <Preferences.h>
#include <esp_netif.h>
#include "config.h"

/* NAPT 兼容：Arduino-ESP32 v3(IDF5) 用 esp_netif_napt_enable；
 * v2(IDF4) 用 lwip 的 ip_napt_enable */
#if ESP_IDF_VERSION_MAJOR >= 5
  #define HAVE_ESP_NETIF_NAPT 1
#else
  #include "lwip/lwip_napt.h"
#endif

SdFs     sd;
SPIClass sdSPI(VSPI);
WebServer server(80);
Preferences prefs;

String staSsid, staPass;          // 上游（要中继的那个 WiFi）
String apSsid, apPass;           // 板子自己的热点
bool   sdMounted = false;
bool   naptOn = false;
FsFile uploadFile;
uint32_t lastReconnect = 0;
uint32_t lastStatus = 0;

/* ------------------------------------------------------------------ */
/* 基础工具                                                            */
/* ------------------------------------------------------------------ */
String esc(const String &s) {
  String o;
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '"' || c == '\\') o += '\\';
    if (c == '\n') { o += "\\n"; continue; }
    if (c == '\r') { o += "\\r"; continue; }
    o += c;
  }
  return o;
}

String urlDecode(const String &s) {
  String out;
  for (int i = 0; i < (int)s.length(); i++) {
    if (s[i] == '%' && i + 2 < (int)s.length()) {
      char hex[3] = { s[i + 1], s[i + 2], 0 };
      out += (char)strtol(hex, nullptr, 16);
      i += 2;
    } else if (s[i] == '+') {
      out += ' ';
    } else {
      out += s[i];
    }
  }
  return out;
}

String urlEncode(const String &s) {
  String out;
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (isalnum((uint8_t)c) || c == '-' || c == '_' || c == '.' || c == '~' || c == '/') {
      out += c;
    } else {
      char buf[6];
      snprintf(buf, sizeof(buf), "%%%02X", (uint8_t)c);
      out += buf;
    }
  }
  return out;
}

/* 规范化 SD 路径：去 .. / . / 重复斜杠，保证以 / 开头 */
String normalizePath(String p) {
  p = urlDecode(p);
  if (!p.startsWith("/")) p = "/" + p;
  String parts[16];
  int n = 0;
  int start = 0;
  for (int i = 1; i <= (int)p.length(); i++) {
    if (i == (int)p.length() || p[i] == '/') {
      String seg = p.substring(start, i);
      if (seg == "" || seg == ".") {
        // 跳过
      } else if (seg == "..") {
        if (n > 0) n--;
      } else if (n < 16) {
        parts[n++] = seg;
      }
      start = i + 1;
    }
  }
  String out = "/";
  for (int k = 0; k < n; k++) {
    out += parts[k];
    if (k < n - 1) out += "/";
  }
  return out;
}

String joinPath(const String &dir, const String &name) {
  if (dir == "/") return "/" + name;
  return dir + "/" + name;
}

String baseName(const String &p) {
  int i = p.lastIndexOf('/');
  return i < 0 ? p : p.substring(i + 1);
}

String mimeOf(const String &path) {
  String l = path;
  l.toLowerCase();
  if (l.endsWith(".html") || l.endsWith(".htm")) return "text/html; charset=utf-8";
  if (l.endsWith(".txt"))  return "text/plain; charset=utf-8";
  if (l.endsWith(".md"))   return "text/plain; charset=utf-8";
  if (l.endsWith(".jpg") || l.endsWith(".jpeg")) return "image/jpeg";
  if (l.endsWith(".png"))  return "image/png";
  if (l.endsWith(".gif"))  return "image/gif";
  if (l.endsWith(".bmp"))  return "image/bmp";
  if (l.endsWith(".pdf"))  return "application/pdf";
  if (l.endsWith(".zip"))  return "application/zip";
  if (l.endsWith(".json")) return "application/json; charset=utf-8";
  if (l.endsWith(".mp3"))  return "audio/mpeg";
  if (l.endsWith(".mp4"))  return "video/mp4";
  return "application/octet-stream";
}

uint64_t totalBytes() {
  if (!sd.card()) return 0;
  return (uint64_t)sd.card()->sectorCount() * 512ULL;
}

const char *fatTypeName() {
  if (!sdMounted) return "-";
  uint8_t t = sd.vol()->fatType();
  if (t == FAT_TYPE_EXFAT) return "exFAT";
  if (t == 16) return "FAT16";
  if (t == 32) return "FAT32";
  return "unknown";
}

/* ------------------------------------------------------------------ */
/* NAPT：把 AP 下行终端的流量转发到 STA 上行                            */
/* ------------------------------------------------------------------ */
void enableNapt() {
  if (naptOn) return;
  esp_netif_t *ap = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
  if (!ap) { Serial.println("[NAPT] 未找到 AP netif"); return; }

#ifdef HAVE_ESP_NETIF_NAPT
  esp_err_t err = esp_netif_napt_enable(ap);
  if (err == ESP_OK) {
    naptOn = true;
    Serial.println("[NAPT] 已使能 (esp_netif)");
  } else {
    Serial.printf("[NAPT] 使能失败, err=%d\n", err);
  }
#else
  esp_netif_ip_info_t ipInfo;
  if (esp_netif_get_ip_info(ap, &ipInfo) == ESP_OK) {
    ip_napt_enable(&ipInfo.ip, 1);
    naptOn = true;
    Serial.println("[NAPT] 已使能 (lwip_napt)");
  } else {
    Serial.println("[NAPT] 读取 AP IP 失败");
  }
#endif
}

/* ------------------------------------------------------------------ */
/* WiFi 启停                                                            */
/* ------------------------------------------------------------------ */
void connectSta() {
  if (staSsid.isEmpty()) return;
  Serial.printf("[STA] 正在连接上游: %s\n", staSsid.c_str());
  WiFi.begin(staSsid.c_str(), staPass.c_str());
}

void startAp() {
  IPAddress apIp(AP_IP_OCT1, AP_IP_OCT2, AP_IP_OCT3, AP_IP_OCT4);
  IPAddress apGw(AP_GATEWAY_OCT1, AP_GATEWAY_OCT2, AP_GATEWAY_OCT3, AP_GATEWAY_OCT4);
  IPAddress mask(AP_SUBNET);
  WiFi.softAPConfig(apIp, apGw, mask);
  const char *pass = apPass.isEmpty() ? nullptr : apPass.c_str();
  bool ok = WiFi.softAP(apSsid.c_str(), pass, 1, 0, 4);
  delay(300);
  Serial.printf("[AP] 热点: %s  %s  IP=%s  终端=%d\n",
                apSsid.c_str(), ok ? "已开启" : "开启失败",
                WiFi.softAPIP().toString().c_str(),
                WiFi.softAPgetStationNum());
}

/* ------------------------------------------------------------------ */
/* 状态 / SD 文件管理                                                   */
/* ------------------------------------------------------------------ */
void handleStatus() {
  bool linked = WiFi.status() == WL_CONNECTED;
  String j = "{";
  // 中继 / AP 状态
  j += "\"sta\":" + String(linked ? "true" : "false") + ",";
  j += "\"staSsid\":\"" + esc(linked ? WiFi.SSID() : "") + "\",";
  j += "\"staIp\":\"" + esc(linked ? WiFi.localIP().toString() : "") + "\",";
  j += "\"rssi\":" + String(linked ? WiFi.RSSI() : 0) + ",";
  j += "\"apSsid\":\"" + esc(WiFi.softAPSSID()) + "\",";
  j += "\"apIp\":\"" + esc(WiFi.softAPIP().toString()) + "\",";
  j += "\"clients\":" + String(WiFi.softAPgetStationNum()) + ",";
  j += "\"napt\":" + String(naptOn ? "true" : "false") + ",";
  // SD 状态
  j += "\"mounted\":" + String(sdMounted ? "true" : "false") + ",";
  j += "\"fatType\":\"" + String(fatTypeName()) + "\",";
  j += "\"totalBytes\":" + String(totalBytes());
  j += "}";
  server.send(200, "application/json; charset=utf-8", j);
}

void handleList() {
  if (!sdMounted) {
    server.send(200, "application/json; charset=utf-8", "{\"error\":\"SD 未挂载\"}");
    return;
  }
  String dir = normalizePath(server.arg("path"));
  FsFile d;
  bool openOk = (dir == "/") ? d.openRoot(sd.vol())
                             : d.open(sd.vol(), dir.c_str(), O_READ);
  if (!openOk) {
    server.send(404, "application/json; charset=utf-8", "{\"error\":\"目录不存在\"}");
    return;
  }
  String json = "[";
  bool first = true;
  FsFile f;
  while (f.openNextFile(d)) {
    char nm[64];
    f.getName(nm, sizeof(nm));
    bool isdir = f.isDir();
    String full = joinPath(dir, nm);
    if (!first) json += ",";
    first = false;
    json += "{\"name\":\"" + esc(nm) + "\","
         +  "\"dir\":" + (isdir ? "true" : "false") + ","
         +  "\"size\":" + String(f.fileSize()) + ","
         +  "\"path\":\"" + esc(full) + "\"}";
    f.close();
  }
  d.close();
  json += "]";
  server.send(200, "application/json; charset=utf-8", json);
}

void streamFile(FsFile &f, const String &path, bool attachment) {
  if (attachment) {
    String fname = baseName(path);
    server.sendHeader("Content-Disposition", "attachment; filename=\"" + fname + "\"");
  }
  server.setContentLength((size_t)f.fileSize());
  server.send(200, mimeOf(path), "");
  uint8_t buf[TRANSFER_BUF_SIZE];
  while (f.available() > 0 && server.client().connected()) {
    int n = f.read(buf, sizeof(buf));
    if (n <= 0) break;
    server.client().write(buf, n);
  }
}

void handleDownload() {
  if (!sdMounted) { server.send(503, "text/plain; charset=utf-8", "SD 未挂载"); return; }
  String p = normalizePath(server.arg("path"));
  FsFile f;
  if (!f.open(sd.vol(), p.c_str(), O_READ)) { server.send(404, "text/plain; charset=utf-8", "文件不存在"); return; }
  if (f.isDir()) { f.close(); server.send(400, "text/plain; charset=utf-8", "这是目录"); return; }
  streamFile(f, p, true);
  f.close();
}

void handleUploadResp() {
  server.send(200, "application/json; charset=utf-8", "{\"ok\":true}");
}

void handleUploadData() {
  HTTPUpload &up = server.upload();
  if (up.status == UPLOAD_FILE_START) {
    String dir = normalizePath(server.arg("path"));
    String name = baseName(String(up.filename));
    String full = joinPath(dir, name);
    uploadFile.open(sd.vol(), full.c_str(), O_WRITE | O_CREAT | O_TRUNC);
    Serial.printf("[UP] start %s\n", full.c_str());
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (uploadFile) uploadFile.write(up.buf, up.currentSize);
  } else if (up.status == UPLOAD_FILE_END) {
    uploadFile.close();
    Serial.println("[UP] done");
  }
}

void handleMkdir() {
  if (!sdMounted) { server.send(503, "application/json", "{\"ok\":false}"); return; }
  String p = normalizePath(server.arg("path"));
  bool ok = sd.vol()->mkdir(p.c_str(), true);
  server.send(ok ? 200 : 500, "application/json; charset=utf-8",
              String("{\"ok\":") + (ok ? "true" : "false") + "}");
}

void handleDelete() {
  if (!sdMounted) { server.send(503, "application/json", "{\"ok\":false}"); return; }
  String p = normalizePath(server.arg("path"));
  FsFile f;
  bool exists = f.open(sd.vol(), p.c_str(), O_READ);
  if (!exists) { server.send(404, "application/json", "{\"ok\":false}"); return; }
  bool isdir = f.isDir();
  f.close();
  bool ok = isdir ? sd.vol()->rmdir(p.c_str()) : sd.vol()->remove(p.c_str());
  server.send(ok ? 200 : 500, "application/json; charset=utf-8",
              String("{\"ok\":") + (ok ? "true" : "false") + "}");
}

void handleFormat() {
  if (!sdMounted) { server.send(503, "text/plain", "SD 未挂载"); return; }
  if (server.arg("confirm") != "YES") {
    server.send(400, "text/plain; charset=utf-8", "需要 confirm=YES 才会格式化");
    return;
  }
  server.send(200, "text/plain; charset=utf-8", "正在格式化，完成后自动重启…");
  delay(300);
  sd.end();
  bool ok = sd.format(&Serial);
  Serial.printf("[FORMAT] ok=%d\n", ok);
  delay(800);
  ESP.restart();
}

/* ------------------------------------------------------------------ */
/* 中继配网：扫描 / 保存 / 恢复出厂                                      */
/* ------------------------------------------------------------------ */
void handleScan() {
  int n = WiFi.scanNetworks();
  String json = "[";
  for (int i = 0; i < n; i++) {
    if (i) json += ",";
    bool open = WiFi.encryptionType(i) == WIFI_AUTH_OPEN;
    json += "{\"ssid\":\"" + esc(WiFi.SSID(i)) + "\","
         +  "\"rssi\":" + WiFi.RSSI(i) + ","
         +  "\"chan\":" + WiFi.channel(i) + ","
         +  "\"open\":" + (open ? "true" : "false") + "}";
  }
  json += "]";
  WiFi.scanDelete();
  server.send(200, "application/json; charset=utf-8", json);
}

void handleSave() {
  String s  = server.arg("sta_ssid");
  String p  = server.arg("sta_pass");
  String a  = server.arg("ap_ssid");
  String ap = server.arg("ap_pass");
  s.trim(); p.trim(); a.trim(); ap.trim();

  prefs.putString("sta_ssid", s);
  prefs.putString("sta_pass", p);
  prefs.putString("ap_ssid", a.isEmpty() ? DEFAULT_AP_SSID : a);
  prefs.putString("ap_pass", ap);

  server.send(200, "text/html; charset=utf-8",
              "已保存，2 秒后重启…<meta http-equiv='refresh' content='2;url=/'>");
  delay(600);
  ESP.restart();
}

void handleFactory() {
  prefs.clear();
  server.send(200, "text/plain; charset=utf-8", "已恢复出厂，重启中…");
  delay(600);
  ESP.restart();
}

/* ------------------------------------------------------------------ */
/* WebDAV                                                              */
/* ------------------------------------------------------------------ */
String davToSd(const String &uri) {
  String p = uri.substring(String(WEBDAV_PREFIX).length());
  if (p == "") p = "/";
  return normalizePath(p);
}

String davHref(const String &sdPath) {
  String h = String(WEBDAV_PREFIX) + (sdPath == "/" ? "/" : sdPath);
  return urlEncode(h);
}

String davResponse(const String &path, bool isdir, uint64_t size) {
  String r = "<d:response><d:href>" + davHref(path) + "</d:href>";
  r += "<d:propstat><d:prop>";
  r += "<d:resourcetype>" + String(isdir ? "<d:collection/>" : "") + "</d:resourcetype>";
  String dn = baseName(path);
  if (dn == "") dn = "/";
  r += "<d:displayname>" + esc(dn) + "</d:displayname>";
  if (!isdir) r += "<d:getcontentlength>" + String(size) + "</d:getcontentlength>";
  r += "</d:prop><d:status>HTTP/1.1 200 OK</d:status></d:propstat></d:response>";
  return r;
}

void davPropfind(const String &sdPath) {
  FsFile d;
  bool ok = (sdPath == "/") ? d.openRoot(sd.vol())
                            : d.open(sd.vol(), sdPath.c_str(), O_READ);
  if (!ok) { server.send(404, "text/plain", "not found"); return; }
  String xml = "<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n";
  xml += "<d:multistatus xmlns:d=\"DAV:\">";
  xml += davResponse(sdPath, d.isDir(), d.fileSize());
  FsFile f;
  while (f.openNextFile(d)) {
    char nm[64];
    f.getName(nm, sizeof(nm));
    String child = joinPath(sdPath, nm);
    xml += davResponse(child, f.isDir(), f.fileSize());
    f.close();
  }
  d.close();
  xml += "</d:multistatus>";
  server.send(207, "application/xml; charset=utf-8", xml);
}

void davGet(const String &sdPath) {
  FsFile f;
  if (!f.open(sd.vol(), sdPath.c_str(), O_READ)) { server.send(404, "text/plain", "not found"); return; }
  if (f.isDir()) { f.close(); server.send(405, "text/plain", "collection"); return; }
  streamFile(f, sdPath, false);
  f.close();
}

void davPut(const String &sdPath) {
  String body = server.arg("plain");
  FsFile f;
  f.open(sd.vol(), sdPath.c_str(), O_WRITE | O_CREAT | O_TRUNC);
  if (!f) { server.send(500, "text/plain", "open failed"); return; }
  if (body.length()) f.write(body.c_str(), body.length());
  f.close();
  server.send(201, "text/plain", "created");
}

void handleNotFound() {
  String method = http_method_str(server.method());
  String uri = server.uri();

  if (uri.startsWith(WEBDAV_PREFIX)) {
    String sp = davToSd(uri);
    if (method == "OPTIONS") {
      server.sendHeader("DAV", "1,2");
      server.sendHeader("Allow", "OPTIONS,GET,HEAD,PUT,DELETE,MKCOL,PROPFIND");
      server.send(200, "text/plain", "");
      return;
    }
    if (!sdMounted) { server.send(503, "text/plain", "SD 未挂载"); return; }
    if (method == "PROPFIND") { davPropfind(sp); return; }
    if (method == "MKCOL") {
      bool ok = sd.vol()->mkdir(sp.c_str(), true);
      server.send(ok ? 201 : 500, "text/plain", ok ? "created" : "fail");
      return;
    }
    if (method == "DELETE") {
      FsFile f;
      bool ex = f.open(sd.vol(), sp.c_str(), O_READ);
      bool isd = ex && f.isDir();
      if (ex) f.close();
      bool ok = isd ? sd.vol()->rmdir(sp.c_str()) : sd.vol()->remove(sp.c_str());
      server.send(ok ? 204 : 404, "text/plain", "");
      return;
    }
    if (method == "GET" || method == "HEAD") { davGet(sp); return; }
    if (method == "PUT") { davPut(sp); return; }
    server.send(405, "text/plain", "method not allowed");
    return;
  }
  server.send(404, "text/plain; charset=utf-8", "404 未找到");
}

/* ------------------------------------------------------------------ */
/* 网页界面（中继配置 + SD 文件管理，同页双面板）                        */
/* ------------------------------------------------------------------ */
const char PAGE_HTML[] = R"HTML(
<!doctype html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>ESP32 中继 + SD 读卡器</title>
<style>
  body{font-family:-apple-system,"Microsoft YaHei",sans-serif;margin:0;padding:16px;background:#f4f6f8;color:#1f2937}
  h1{font-size:19px;margin:0 0 10px}
  h2{font-size:15px;margin:0 0 10px}
  .card{background:#fff;border-radius:12px;padding:14px;margin-bottom:12px;box-shadow:0 1px 4px rgba(0,0,0,.08)}
  #status,#sdstatus{font-size:13px;color:#444;line-height:1.7}
  table{width:100%;border-collapse:collapse;font-size:14px}
  td{padding:8px 6px;border-bottom:1px solid #eee;word-break:break-all}
  a{color:#2563eb;text-decoration:none}
  .op a{margin-right:10px;font-size:13px}
  .dir{font-weight:600}
  .muted{color:#6b7280;font-size:12px}
  button{padding:9px 12px;border:0;border-radius:8px;background:#2563eb;color:#fff;font-size:14px;cursor:pointer}
  button.danger{background:#dc2626}
  .bar{display:flex;flex-wrap:wrap;gap:10px;align-items:center;margin-top:10px}
  input,select{padding:9px;border:1px solid #ccc;border-radius:8px;font-size:14px;box-sizing:border-box}
  label{display:block;font-size:13px;margin:8px 0 4px}
  .row{display:flex;gap:10px;flex-wrap:wrap}
  .row>div{flex:1;min-width:150px}
  .ok{color:#16a34a}.bad{color:#dc2626}
  input[type=file]{font-size:13px}
</style>
</head>
<body>
<h1>ESP32 中继 + SD 读卡器</h1>

<div class="card">
  <h2>① 中继 / 热点状态</h2>
  <div id="status">加载中…</div>
</div>

<div class="card">
  <h2>② 配置上游 WiFi 与本机热点</h2>
  <form method="post" action="/save">
    <div class="row">
      <div>
        <label>上游 WiFi（要中继的路由）</label>
        <select name="sta_ssid" id="sta_ssid"></select>
      </div>
      <div>
        <label>上游 WiFi 密码</label>
        <input name="sta_pass" type="text" placeholder="路由器密码" style="width:100%">
      </div>
    </div>
    <div class="row">
      <div>
        <label>本机热点名称</label>
        <input name="ap_ssid" id="ap_ssid" style="width:100%">
      </div>
      <div>
        <label>本机热点密码（留空 = 开放）</label>
        <input name="ap_pass" type="text" style="width:100%">
      </div>
    </div>
    <div class="bar">
      <button type="submit">保存并重启中继</button>
      <a href="/factory" class="muted">恢复出厂配置</a>
    </div>
  </form>
  <p class="muted">保存后板子自动重启，用上面的上游 WiFi 建立中继；配置存在本地，掉电不丢。</p>
</div>

<div class="card">
  <div id="sdstatus">SD 状态加载中…</div>
</div>

<div class="card">
  <div class="bar">
    <button onclick="go(current)">刷新</button>
    <button onclick="upDir()">上级目录</button>
    <label class="muted">上传到当前目录：</label>
    <input type="file" id="upfile" multiple>
    <button onclick="doMkdir()">新建目录</button>
    <button class="danger" onclick="doFormat()">格式化 SD 卡</button>
  </div>
</div>

<div class="card">
  <table><tbody id="rows"></tbody></table>
  <div class="muted" id="empty" style="display:none">空目录</div>
</div>

<script>
let current = "/";

function fmtSize(n){
  if(n < 1024) return n + " B";
  const u=["KB","MB","GB","TB"]; let i=-1;
  do{ n/=1024; i++; }while(n>=1024 && i<u.length-1);
  return n.toFixed(1)+" "+u[i];
}
function esc(s){return s.replace(/&/g,"&amp;").replace(/</g,"&lt;").replace(/>/g,"&gt;").replace(/"/g,"&quot;");}

async function loadStatus(){
  try{
    const d = await (await fetch("/status")).json();
    let s = d.sta
      ? `<span class="ok">上游已连接</span> ${esc(d.staSsid)}，IP ${esc(d.staIp)}，信号 ${d.rssi} dBm`
      : `<span class="bad">上游未连接</span>，请在下方选择要中继的 WiFi`;
    s += `<br>本机热点 ${esc(d.apSsid)}（${esc(d.apIp)}），已接 ${d.clients} 台终端，NAPT ${d.napt?'<span class="ok">开</span>':'关'}`;
    document.getElementById("status").innerHTML = s;
    document.getElementById("ap_ssid").value = d.apSsid;

    let sd = d.mounted
      ? `SD：<span class="ok">已挂载</span>（${esc(d.fatType)}，总容量 ${fmtSize(d.totalBytes)}）`
      : `<span class="bad">SD 未挂载</span>，请检查卡槽 / 卡格式`;
    document.getElementById("sdstatus").innerHTML = sd;
  }catch(e){ document.getElementById("status").textContent = "状态获取失败"; }
}

async function loadScan(){
  try{
    const list = await (await fetch("/scan")).json();
    const sel = document.getElementById("sta_ssid");
    sel.innerHTML = '';
    list.forEach(w=>{
      const o = document.createElement("option");
      o.value = w.ssid; o.textContent = `${w.ssid}  (${w.rssi} dBm${w.open?',开放':''})`;
      sel.appendChild(o);
    });
  }catch(e){}
}

async function listDir(path){
  current = path;
  const r = await fetch("/list?path="+encodeURIComponent(path));
  const list = await r.json();
  const rows = document.getElementById("rows");
  rows.innerHTML = "";
  document.getElementById("empty").style.display = list.length ? "none" : "block";
  list.forEach(it=>{
    const tr = document.createElement("tr");
    let nameCell, opCell;
    if(it.dir){
      nameCell = "<td class='dir'><a href='#' onclick=\"go('"+esc(it.path)+"');return false;\">📁 "+esc(it.name)+"</a></td>";
      opCell = "<td class='op'><a href='#' onclick=\"del('"+esc(it.path)+"','"+esc(it.name)+"',true)\">删除</a></td>";
    }else{
      nameCell = "<td>📄 "+esc(it.name)+"</td>";
      opCell = "<td class='op'><a href='/download?path="+encodeURIComponent(it.path)+"'>下载</a><a href='#' onclick=\"del('"+esc(it.path)+"','"+esc(it.name)+"',false)\">删除</a></td>";
    }
    tr.innerHTML = nameCell + "<td class='muted'>"+(it.dir?"":fmtSize(it.size))+"</td>" + opCell;
    rows.appendChild(tr);
  });
}

function go(p){ listDir(p); }
function upDir(){
  if(current==="/") return;
  const i=current.lastIndexOf("/");
  listDir(i<=0?"/":current.substring(0,i));
}

async function del(path,name,isDir){
  if(!confirm("确定删除 "+(isDir?"目录":"文件")+" "+name+" ？")) return;
  await fetch("/delete?path="+encodeURIComponent(path),{method:"POST"});
  listDir(current);
}

async function doMkdir(){
  const name=prompt("新目录名：");
  if(!name) return;
  const path = current==="/" ? "/"+name : current+"/"+name;
  await fetch("/mkdir?path="+encodeURIComponent(path),{method:"POST"});
  listDir(current);
}

async function upload(){
  const f=document.getElementById("upfile").files;
  if(!f.length) return;
  for(const file of f){
    const fd=new FormData(); fd.append("file",file);
    await fetch("/upload?path="+encodeURIComponent(current),{method:"POST",body:fd});
  }
  listDir(current);
}

async function doFormat(){
  if(!confirm("警告：格式化会清空整张 SD 卡！确定继续？")) return;
  if(!confirm("再次确认：所有文件将被删除，不可恢复！")) return;
  await fetch("/format?confirm=YES",{method:"POST"});
  alert("已开始格式化，板子将自动重启。");
}

document.getElementById("upfile").addEventListener("change",upload);

loadStatus(); listDir("/"); loadScan();
setInterval(loadStatus, 3000);
</script>
</body>
</html>
)HTML";

void handleRoot() {
  server.send(200, "text/html; charset=utf-8", PAGE_HTML);
}

/* ------------------------------------------------------------------ */
/* setup / loop                                                        */
/* ------------------------------------------------------------------ */
void setup() {
  Serial.begin(SERIAL_BAUD);
  delay(200);
  Serial.println("\n=== ESP32 Repeater + SD Reader ===");

  prefs.begin(NVS_NAMESPACE, false);
  staSsid = prefs.getString("sta_ssid", "");
  staPass = prefs.getString("sta_pass", "");
  apSsid  = prefs.getString("ap_ssid",  DEFAULT_AP_SSID);
  apPass  = prefs.getString("ap_pass",  DEFAULT_AP_PASS);

  WiFi.persistent(false);
  WiFi.mode(WIFI_AP_STA);
  WiFi.setSleep(false);              // 中继场景关闭 modem-sleep，吞吐更稳
  startAp();

  /* 先把网页 / WebDAV 服务注册并起来：SD 未挂载时网页仍能打开 */
  server.on("/", handleRoot);
  server.on("/status", handleStatus);
  server.on("/scan",  handleScan);
  server.on("/list", handleList);
  server.on("/download", handleDownload);
  server.on("/upload", HTTP_POST, handleUploadResp, handleUploadData);
  server.on("/mkdir", HTTP_POST, handleMkdir);
  server.on("/delete", HTTP_POST, handleDelete);
  server.on("/format", HTTP_POST, handleFormat);
  server.on("/save",  HTTP_POST, handleSave);
  server.on("/factory", handleFactory);
  server.on("/favicon.ico", []() { server.send(204, "text/plain", ""); });
  server.onNotFound(handleNotFound);
  server.begin();
  Serial.println("[3] Web server up");
  Serial.flush();

  Serial.println("[4] SD SPI begin...");
  Serial.flush();
  sdSPI.begin(SD_PIN_SCK, SD_PIN_MISO, SD_PIN_MOSI, SD_PIN_CS);

  Serial.println("[5] SD begin...");
  Serial.flush();
  sdMounted = sd.begin(SdSpiConfig(SD_PIN_CS, SHARED_SPI,
                                   SD_SCK_MHZ(SD_SCK_MHZ_VAL), &sdSPI));
  Serial.printf("[6] SD mounted=%d fatType=%s sectors=%lu\n",
                sdMounted, fatTypeName(),
                sdMounted ? (unsigned long)sd.card()->sectorCount() : 0UL);
  Serial.flush();

  if (!staSsid.isEmpty()) connectSta();

  Serial.printf("[Web] http://%s   WebDAV: http://%s%s\n",
                WiFi.softAPIP().toString().c_str(),
                WiFi.softAPIP().toString().c_str(), WEBDAV_PREFIX);
  Serial.flush();
}

void loop() {
  server.handleClient();

  bool linked = WiFi.status() == WL_CONNECTED;
  if (linked) {
    enableNapt();
  } else {
    naptOn = false;
    if (!staSsid.isEmpty() && millis() - lastReconnect > STA_RECONNECT_MS) {
      lastReconnect = millis();
      WiFi.disconnect();
      connectSta();
    }
  }

  if (millis() - lastStatus > STATUS_REFRESH_MS) {
    lastStatus = millis();
    Serial.println("----------------------------------------");
    Serial.printf("[STA] %s  SSID=%s  IP=%s  RSSI=%d\n",
                  linked ? "已连接" : "未连接",
                  linked ? WiFi.SSID().c_str() : "-",
                  linked ? WiFi.localIP().toString().c_str() : "-",
                  linked ? WiFi.RSSI() : 0);
    Serial.printf("[AP ] SSID=%s  IP=%s  终端=%d  NAPT=%s\n",
                  WiFi.softAPSSID().c_str(),
                  WiFi.softAPIP().toString().c_str(),
                  WiFi.softAPgetStationNum(),
                  naptOn ? "ON" : "OFF");
    Serial.printf("[SD ] mounted=%d fatType=%s\n", sdMounted, fatTypeName());
  }
}
