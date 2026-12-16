#include <Arduino.h>
#include <FastLED.h>
#include <WiFi.h>
#include <ESPAsyncWebServer.h>
#include <base64.h>

#define FB_NO_FILE
#include <FastBot2Client.h>
#include "BotTransportClient.h"

BotTransportClient transportClient;
FastBot2Client bot(transportClient);

#include <Preferences.h>
Preferences preferences;

const uint8_t PIN_BTN = 4;
const uint8_t PIN_CONTROL = 5;

const uint8_t NUM_LEDS = 1;
const uint8_t LED_PIN = 48;
CRGB leds[NUM_LEDS];
bool needLedToShutoff = false;
uint32_t blinkTimer = 0;

// RF/TSPU-tuned timings
const int32_t CONNECT_TIMEOUT_MS = 6000;
const uint16_t BOT_RESPONSE_TIMEOUT_MS = 6000;
const uint16_t BOT_LONG_POLL_MS = 20000;
const uint32_t WIFI_INITIAL_CONNECT_TIMEOUT_MS = 15000;
const uint32_t WIFI_RECONNECT_INTERVAL_MS = 10000;
const uint32_t RESTART_DELAY_MS = 1500;
const uint32_t LED_BLINK_DURATION_MS = 200;
const uint32_t RELAY_PULSE_MS = 100;
const uint32_t BUTTON_COOLDOWN_MS = 1000;
const uint32_t BOT_ACTIVATE_DELAY_MS = 5000;

AsyncWebServer server(80);
IPAddress local_ip(192, 168, 1, 1);
IPAddress gateway(192, 168, 1, 1);
IPAddress subnet(255, 255, 255, 0);
bool isBotMode = false;
uint32_t botActivateTimer = 0;
bool isBotActive = false;
bool bootLogSent = false;
uint32_t wifiReconnectTimer = 0;
bool needRestart = false;
uint32_t restartTimer = 0;

SemaphoreHandle_t controlMutex = nullptr;
volatile uint8_t pendingButtonLogs = 0;
volatile bool pendingBlink = false;
volatile uint32_t pendingBlinkColor = 0;

void logToChat(String text, String username)
{
  if (WiFi.status() != WL_CONNECTED) { return; }
  fb::Message msg;
  msg.text = username;
  msg.text += ": ";
  msg.text += text;
  msg.chatID = preferences.getString("logChatId");
  bot.sendMessage(msg);
}

void blink(CRGB color)
{
  leds[0] = color;
  FastLED.show();
  blinkTimer = millis() + LED_BLINK_DURATION_MS;
  needLedToShutoff = true;
}

void requestBlink(CRGB color)
{
  pendingBlinkColor = ((uint32_t)color.r << 16) | ((uint32_t)color.g << 8) | (uint32_t)color.b;
  pendingBlink = true;
}

void pulseBarrierControl()
{
  if (controlMutex != nullptr)
  {
    xSemaphoreTake(controlMutex, portMAX_DELAY);
  }
  digitalWrite(PIN_CONTROL, 1);
  vTaskDelay(pdMS_TO_TICKS(RELAY_PULSE_MS));
  digitalWrite(PIN_CONTROL, 0);
  if (controlMutex != nullptr)
  {
    xSemaphoreGive(controlMutex);
  }
}

void buttonTask(void *param)
{
  (void)param;
  for (;;)
  {
    if (digitalRead(PIN_BTN))
    {
      requestBlink(CRGB::Green);
      pulseBarrierControl();
      if (pendingButtonLogs < 10)
      {
        pendingButtonLogs++;
      }
      vTaskDelay(pdMS_TO_TICKS(BUTTON_COOLDOWN_MS));
    }
    else
    {
      vTaskDelay(pdMS_TO_TICKS(20));
    }
  }
}

void botSendMessage(String message, su::Value chatId)
{
  fb::Message msg;
  msg.text = message;
  msg.chatID = chatId;
  bot.sendMessage(msg);
}

void doOpenOrClose(String initiator)
{
  blink(CRGB::Green);
  pulseBarrierControl();
  logToChat("Открыто/Закрыто", initiator);
}

void doHelp(su::Value chatId)
{
  String str = "";
  str += "Добавить пользователя (макс 30): \n/useradd nickname\n";
  str += "Удалить пользователя: \n/userdelete nickname\n";
  str += "Добавить администратора (макс 5): \n/adminadd nickname\n";
  str += "Удалить администратора: \n/admindelete nickname\n\n";
  str += "Чтобы узнать id чата для лога, сначала надо добавить бота в этот чат, после чего ввести в нём \n/getid\n\n";
  str += "Чтобы перенастроить подключение к сети или прокси - требуется перезагрузить устройство с зажатой кнопкой, подключиться к Wifi-сети ShlagbaumBot 12345678, зайти на адрес 192.168.1.1\n\n";
  fb::Message msg(str, chatId);
  bot.sendMessage(msg);
}

void doGetAdmins(su::Value chatId)
{
  String str = "Список администраторов:\n";
  str += "@alextrof94\n";
  for (int i = 0; i < 5; i++)
  {
    String adminKey = "admin" + String(i);
    if (preferences.isKey(adminKey.c_str()))
    {
      String admin = preferences.getString(adminKey.c_str(), "");
      if (admin == "") { continue; }
      str += "@" + admin + "\n";
    }
  }
  botSendMessage(str, chatId);
}

void doGetUsers(su::Value chatId)
{
  String str = "Список пользователей:\n";
  for (int i = 0; i < 30; i++)
  {
    String userKey = "user" + String(i);
    if (preferences.isKey(userKey.c_str()))
    {
      String user = preferences.getString(userKey.c_str(), "");
      if (user == "") { continue; }
      str += "@" + user + "\n";
    }
  }
  if (str == "Список пользователей:\n")
  {
    str += "Пользователей нет";
  }
  botSendMessage(str, chatId);
}

bool getIsAdmin(String username)
{
  if (username == "alextrof94") { return true; }
  for (int i = 0; i < 5; i++)
  {
    String adminKey = "admin" + String(i);
    if (preferences.isKey(adminKey.c_str()))
    {
      String admin = preferences.getString(adminKey.c_str(), "");
      if (admin == "") { continue; }
      if (admin == username)
      {
        return true;
      }
    }
  }
  return false;
}

bool getIsUser(String username)
{
  for (int i = 0; i < 30; i++)
  {
    String userKey = "user" + String(i);
    if (preferences.isKey(userKey.c_str()))
    {
      String user = preferences.getString(userKey.c_str(), "");
      if (user == "") { continue; }
      if (user == username)
      {
        return true;
      }
    }
  }
  return false;
}

void deleteUserOrAdmin(String username, su::Value chatId, bool isNeedToDeleteAdmin, String initiator)
{
  if (username == "") { return; }
  for (int i = 0; i < ((isNeedToDeleteAdmin) ? 5 : 30); i++)
  {
    String userKey = ((isNeedToDeleteAdmin) ? "admin" : "user") + String(i);
    if (preferences.isKey(userKey.c_str()))
    {
      String user = preferences.getString(userKey.c_str(), "");
      if (user == username)
      {
        preferences.putString(userKey.c_str(), "");
        String msg = ((isNeedToDeleteAdmin) ? "Админ " : "Пользователь ");
        msg += username;
        msg += " успешно удалён";
        botSendMessage(msg, chatId);
        logToChat(msg, initiator);
        return;
      }
    }
  }
  String msg = ((isNeedToDeleteAdmin) ? "Админ " : "Пользователь ");
  msg += username;
  msg += " не найден";
  botSendMessage(msg, chatId);
}

void addUserOrAdmin(String username, su::Value chatId, bool isNewUserAdmin, String initiator)
{
  if (username == "") { return; }

  for (int i = 0; i < ((isNewUserAdmin) ? 5 : 30); i++)
  {
    String userKey = ((isNewUserAdmin) ? "admin" : "user") + String(i);
    if (preferences.isKey(userKey.c_str()))
    {
      String user = preferences.getString(userKey.c_str(), "");
      if (user == username)
      {
        String msg = ((isNewUserAdmin) ? "Админ " : "Пользователь ");
        msg += username;
        msg += " уже был добавлен";
        botSendMessage(msg, chatId);
        return;
      }
    }
  }

  int freeIndex = -1;
  for (int i = 0; i < ((isNewUserAdmin) ? 5 : 30); i++)
  {
    String userKey = ((isNewUserAdmin) ? "admin" : "user") + String(i);
    if (preferences.isKey(userKey.c_str()))
    {
      String user = preferences.getString(userKey.c_str(), "");
      if (user != "") { continue; }
      freeIndex = i;
      break;
    }
    else
    {
      freeIndex = i;
      break;
    }
  }
  if (freeIndex > -1)
  {
    String userKey = ((isNewUserAdmin) ? "admin" : "user") + String(freeIndex);
    preferences.putString(userKey.c_str(), username);
    String msg = ((isNewUserAdmin) ? "Админ " : "Пользователь ");
    msg += username;
    msg += " успешно добавлен";
    botSendMessage(msg, chatId);
    logToChat(msg, initiator);
    return;
  }
  else
  {
    String msg = "Достигнуто максимальное количество";
    msg += ((isNewUserAdmin) ? "админов" : "пользователей");
    botSendMessage(msg, chatId);
  }
}

void openMenu(su::Value chatId, bool isAdmin, String text = "")
{
  String outText = "";
  if (text != "") {
    outText += text;
    outText += "\n\n";
  }
  outText += "Управление шлагбаумом";

  fb::Message msg(outText, chatId);

  String menuStr = "Открыть/Закрыть";
  String menuCmds = "openorclose";

  if (isAdmin) {
    menuStr += "\nПомощь по администрированию\nСписок администраторов\nСписок пользователей";
    menuCmds += ";help;getAdmins;getUsers";
  }

  fb::InlineMenu menu(menuStr, menuCmds);
  msg.setInlineMenu(menu);
  bot.sendMessage(msg);
}

void botUpdate(fb::Update& u)
{
  if (!isBotActive) { return; }
  blink(CRGB::Blue);
  su::Value personalChatId = u.message().from().id();
  String thisChatId = u.message().chat().id().toString();
  String initiator = u.message().from().username();
  bool isAdmin = getIsAdmin(u.message().from().username());
  bool isUser = false;

  if (!isAdmin)
  {
    isUser = getIsUser(u.message().from().username());
  }

  if (isAdmin || isUser)
  {
    if (u.isMessage()) { // введено сообщение
      uint32_t userMessageId = u.message().id();
      if (u.message().text().startsWith("/useradd ") && isAdmin) {
        String newUser = u.message().text().substring(strlen("/useradd "));
        addUserOrAdmin(newUser, personalChatId, false, initiator);
      }
      else if (u.message().text().startsWith("/userdelete ") && isAdmin)
      {
        String username = u.message().text().substring(strlen("/userdelete "));
        deleteUserOrAdmin(username, personalChatId, false, initiator);
      }
      else if (u.message().text().startsWith("/adminadd ") && isAdmin)
      {
        String newUser = u.message().text().substring(strlen("/adminadd "));
        addUserOrAdmin(newUser, personalChatId, true, initiator);
      }
      else if (u.message().text().startsWith("/admindelete ") && isAdmin)
      {
        String username = u.message().text().substring(strlen("/admindelete "));
        deleteUserOrAdmin(username, personalChatId, true, initiator);
      }
      else if (u.message().text().startsWith("/users") && isAdmin)
      {
        doGetUsers(personalChatId);
      }
      else if (u.message().text().startsWith("/admins") && isAdmin)
      {
        doGetAdmins(personalChatId);
      }
      else if (u.message().text().startsWith("/getid") && isAdmin)
      {
        botSendMessage(thisChatId, personalChatId);
      }
      else
      {
        bot.deleteMessage(personalChatId, userMessageId); // если белиберда - удалить сообщение пользователя
        openMenu(personalChatId, isAdmin);
      }
    }

    if (u.isQuery()) { // нажата кнопка в меню
      uint32_t queryMessageId = u.query().message().id();
      bot.deleteMessage(personalChatId, queryMessageId);
      switch (u.query().data().hash())
      {
        case su::SH("openorclose"):
          doOpenOrClose(initiator);
          bot.deleteMessage(personalChatId, queryMessageId);
          openMenu(personalChatId, isAdmin, "Открыто/Закрыто");
          break;
        case su::SH("help"):
          doHelp(personalChatId);
          openMenu(personalChatId, isAdmin);
          break;
        case su::SH("getAdmins"):
          doGetAdmins(personalChatId);
          openMenu(personalChatId, isAdmin);
          break;
        case su::SH("getUsers"):
          doGetUsers(personalChatId);
          openMenu(personalChatId, isAdmin);
          break;
      }
      bot.answerCallbackQuery(u.query().id()); // пометить прочитанным
    }
  }
  else
  {
    botSendMessage("Вы не являетесь пользователем шлагбаум бота, попросите администратора вас добавить. Узнать админов можно в казанском чате.", personalChatId);
  }
}

void configureBotProxy()
{
  uint8_t modeVal = preferences.getUChar("proxyMode", static_cast<uint8_t>(ProxyMode::Direct));
  ProxyMode mode = (modeVal <= static_cast<uint8_t>(ProxyMode::HttpReverseLan))
      ? static_cast<ProxyMode>(modeVal)
      : ProxyMode::Direct;

  String proxyHost = preferences.getString("proxyHost", "");
  proxyHost.trim();
  uint16_t proxyPort = preferences.getUShort("proxyPort", 0);
  String proxyPath = preferences.getString("proxyPath", "");
  proxyPath.trim();
  String proxyUser = preferences.getString("proxyUser", "");
  String proxyPass = preferences.getString("proxyPass", "");
  bool proxyClose = preferences.getBool("proxyClose", false);

  transportClient.setConnectTimeoutMs(CONNECT_TIMEOUT_MS);

  if ((mode == ProxyMode::HttpsReverse || mode == ProxyMode::HttpReverseLan) && proxyHost.length() > 0)
  {
    bool useTls = (mode == ProxyMode::HttpsReverse);
    uint16_t port = (proxyPort > 0) ? proxyPort : (useTls ? 443 : 80);

    transportClient.setUseTls(useTls);
    bot.setProxy(proxyHost, port, useTls);
    bot.setProxyPath(proxyPath);

    if (proxyUser.length() > 0 || proxyPass.length() > 0)
    {
      String b64 = base64::encode(proxyUser + ":" + proxyPass);
      b64.replace("\r", "");
      b64.replace("\n", "");
      bot.setProxyAuth("Basic " + b64);
    }
    else
    {
      bot.setProxyAuth("");
    }
    bot.setConnectionClose(proxyClose);
  }
  else
  {
    transportClient.setUseTls(true);
    bot.clearProxy();
    bot.setConnectionClose(proxyClose);
  }
}

String htmlEscape(const String& input)
{
  String out;
  out.reserve(input.length() + 16);
  for (size_t i = 0; i < input.length(); i++)
  {
    char c = input.charAt(i);
    switch (c)
    {
      case '&': out += F("&amp;"); break;
      case '<': out += F("&lt;"); break;
      case '>': out += F("&gt;"); break;
      case '"': out += F("&quot;"); break;
      case '\'': out += F("&#39;"); break;
      default: out += c; break;
    }
  }
  return out;
}

String getPostParam(AsyncWebServerRequest *request, const char *name)
{
  if (request->hasParam(name, true))
  {
    return request->getParam(name, true)->value();
  }
  return "";
}

void handleRoot(AsyncWebServerRequest *request)
{
  String curSsid = preferences.getString("ssid", "");
  bool hasPass = preferences.getString("pass", "").length() > 0;
  bool hasToken = preferences.getString("token", "").length() > 0;
  bool hasLog = preferences.getString("logChatId", "").length() > 0;

  uint8_t curProxyMode = preferences.getUChar("proxyMode", 0);
  if (curProxyMode > 2) curProxyMode = 0;
  String curProxyHost = preferences.getString("proxyHost", "");
  uint16_t curProxyPort = preferences.getUShort("proxyPort", 0);
  String curProxyPath = preferences.getString("proxyPath", "");
  String curProxyUser = preferences.getString("proxyUser", "");
  bool hasProxyPass = preferences.getString("proxyPass", "").length() > 0;
  bool curProxyClose = preferences.getBool("proxyClose", false);

  String html;
  html.reserve(3000);
  html += F("<!DOCTYPE HTML><html><head><meta charset=\"utf-8\">"
            "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
            "<title>ShlagbaumBot Settings</title>"
            "<style>body{font-family:sans-serif;max-width:460px;margin:20px auto;padding:0 12px;}"
            "label{display:block;margin-top:10px;font-weight:bold;}"
            "input[type=text],input[type=password],input[type=number],select{width:100%;padding:8px;box-sizing:border-box;margin-top:4px;}"
            ".chk{margin-top:10px;font-weight:normal;}"
            "hr{margin:18px 0;}"
            "input[type=submit]{margin-top:16px;padding:10px 20px;font-size:16px;width:100%;}</style>"
            "</head><body>"
            "<h1>ShlagbaumBot Settings</h1>"
            "<form method=\"POST\" action=\"/save\">"
            "<label for=\"ssid\">Wi-Fi SSID (имя сети):</label>"
            "<input type=\"text\" id=\"ssid\" name=\"ssid\" value=\"");
  html += htmlEscape(curSsid);
  html += F("\">");

  html += F("<label for=\"pass\">Wi-Fi Password:</label>"
            "<input type=\"password\" id=\"pass\" name=\"pass\" placeholder=\"");
  html += hasPass ? F("задано — оставьте пустым, чтобы не менять") : F("пароль Wi-Fi");
  html += F("\">");

  html += F("<label for=\"token\">Bot token:</label>"
            "<input type=\"password\" id=\"token\" name=\"token\" placeholder=\"");
  html += hasToken ? F("задано — оставьте пустым, чтобы не менять") : F("токен от @BotFather");
  html += F("\">");

  html += F("<label for=\"log\">Log Chat Id:</label>"
            "<input type=\"password\" id=\"log\" name=\"log\" placeholder=\"");
  html += hasLog ? F("задано — оставьте пустым, чтобы не менять") : F("id чата для логов");
  html += F("\">");

  html += F("<hr><h3>Прокси для Telegram</h3>"
            "<label for=\"proxyMode\">Режим работы:</label>"
            "<select id=\"proxyMode\" name=\"proxyMode\">"
            "<option value=\"0\"");
  if (curProxyMode == 0) html += F(" selected");
  html += F(">Без прокси (Direct)</option><option value=\"1\"");
  if (curProxyMode == 1) html += F(" selected");
  html += F(">HTTPS Reverse Proxy (для РФ / ТСПУ)</option><option value=\"2\"");
  if (curProxyMode == 2) html += F(" selected");
  html += F(">HTTP Reverse Proxy (локальный LAN)</option></select>");

  html += F("<label for=\"proxyHost\">Proxy Host (домен или IP):</label>"
            "<input type=\"text\" id=\"proxyHost\" name=\"proxyHost\" placeholder=\"example.com\" value=\"");
  html += htmlEscape(curProxyHost);
  html += F("\">");

  html += F("<label for=\"proxyPort\">Proxy Port (пусто = 443 для HTTPS / 80 для HTTP):</label>"
            "<input type=\"number\" id=\"proxyPort\" name=\"proxyPort\" min=\"1\" max=\"65535\" placeholder=\"443 / 80\" value=\"");
  if (curProxyPort > 0) html += String(curProxyPort);
  html += F("\">");

  html += F("<label for=\"proxyPath\">Proxy Path / Secret (необязательно):</label>"
            "<input type=\"text\" id=\"proxyPath\" name=\"proxyPath\" placeholder=\"/secret\" value=\"");
  html += htmlEscape(curProxyPath);
  html += F("\">");

  html += F("<label for=\"proxyUser\">Proxy Username (необязательно):</label>"
            "<input type=\"text\" id=\"proxyUser\" name=\"proxyUser\" placeholder=\"необязательно\" value=\"");
  html += htmlEscape(curProxyUser);
  html += F("\">");

  html += F("<label for=\"proxyPass\">Proxy Password (необязательно):</label>"
            "<input type=\"password\" id=\"proxyPass\" name=\"proxyPass\" placeholder=\"");
  html += hasProxyPass ? F("задано — оставьте пустым, чтобы не менять") : F("необязательно");
  html += F("\">");

  html += F("<label class=\"chk\"><input type=\"checkbox\" name=\"clearProxyAuth\" value=\"1\"> Очистить логин и пароль прокси</label>");
  html += F("<label class=\"chk\"><input type=\"checkbox\" name=\"proxyClose\" value=\"1\"");
  if (curProxyClose) html += F(" checked");
  html += F("> Connection: close (сброс TCP-сессии, обход лимита 16 КБ ТСПУ)</label>");

  html += F("<input type=\"submit\" value=\"Save\"></form></body></html>");
  request->send(200, "text/html; charset=utf-8", html);
}

void handleSave(AsyncWebServerRequest *request)
{
  String inputSSID = getPostParam(request, "ssid");
  String inputPassword = getPostParam(request, "pass");
  String inputToken = getPostParam(request, "token");
  String inputChatLogId = getPostParam(request, "log");

  String proxyModeStr = getPostParam(request, "proxyMode");
  String proxyHost = getPostParam(request, "proxyHost");
  String proxyPortStr = getPostParam(request, "proxyPort");
  String proxyPath = getPostParam(request, "proxyPath");
  String proxyUser = getPostParam(request, "proxyUser");
  String proxyPass = getPostParam(request, "proxyPass");
  bool clearProxyAuth = request->hasParam("clearProxyAuth", true);
  bool proxyClose = request->hasParam("proxyClose", true);

  proxyHost.trim();
  proxyPortStr.trim();
  proxyPath.trim();
  proxyUser.trim();

  long modeLong = proxyModeStr.toInt();
  if (modeLong < 0 || modeLong > 2) modeLong = 0;
  uint8_t proxyMode = static_cast<uint8_t>(modeLong);

  if (proxyMode != 0 && proxyHost.length() == 0)
  {
    request->send(400, "text/html; charset=utf-8",
                  "<!DOCTYPE HTML><html><head><meta charset=\"utf-8\"></head><body>"
                  "<p>Укажите Proxy Host для выбранного режима прокси.</p>"
                  "<a href=\"/\">Назад</a></body></html>");
    return;
  }

  uint16_t proxyPort = 0;
  if (proxyPortStr.length() > 0)
  {
    long parsedPort = proxyPortStr.toInt();
    if (parsedPort < 1 || parsedPort > 65535)
    {
      request->send(400, "text/html; charset=utf-8",
                    "<!DOCTYPE HTML><html><head><meta charset=\"utf-8\"></head><body>"
                    "<p>Некорректный порт прокси (допустимо 1..65535).</p>"
                    "<a href=\"/\">Назад</a></body></html>");
      return;
    }
    proxyPort = static_cast<uint16_t>(parsedPort);
  }

  if (inputSSID.length() > 0)
  {
    preferences.putString("ssid", inputSSID);
  }
  if (inputPassword.length() > 0)
  {
    preferences.putString("pass", inputPassword);
  }
  if (inputToken.length() > 0)
  {
    preferences.putString("token", inputToken);
  }
  if (inputChatLogId.length() > 0)
  {
    preferences.putString("logChatId", inputChatLogId);
  }

  preferences.putUChar("proxyMode", proxyMode);
  preferences.putString("proxyHost", proxyHost);
  preferences.putUShort("proxyPort", proxyPort);
  preferences.putString("proxyPath", proxyPath);
  preferences.putBool("proxyClose", proxyClose);

  if (clearProxyAuth)
  {
    preferences.putString("proxyUser", "");
    preferences.putString("proxyPass", "");
  }
  else
  {
    preferences.putString("proxyUser", proxyUser);
    if (proxyPass.length() > 0)
    {
      preferences.putString("proxyPass", proxyPass);
    }
  }

  request->send(200, "text/html; charset=utf-8", "Saved. Rebooting...");
  needRestart = true;
  restartTimer = millis() + RESTART_DELAY_MS;
}

void setup()
{
  pinMode(PIN_BTN, INPUT_PULLDOWN);
  pinMode(PIN_CONTROL, OUTPUT);
  digitalWrite(PIN_CONTROL, 0);
  controlMutex = xSemaphoreCreateMutex();

  FastLED.addLeds<WS2812, LED_PIN, GRB>(leds, NUM_LEDS);

  preferences.begin("ShlagbaumBot", false);
  //preferences.putString("admin0", "nickname"); // добавление постоянных админов, 0 - индекс, максимум 5 (т.е. admin4)

  if (digitalRead(PIN_BTN) || !preferences.isKey("ssid") || !preferences.isKey("pass") || !preferences.isKey("token") || !preferences.isKey("logChatId"))
  {
    isBotMode = false;
    blink(CRGB::White);
    WiFi.softAP("ShlagbaumBot", "12345678");
    WiFi.softAPConfig(local_ip, gateway, subnet);
    server.on("/", HTTP_GET, handleRoot);
    server.on("/save", HTTP_POST, handleSave);
    server.begin();
  }
  else
  {
    blink(CRGB::Red);
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(preferences.getString("ssid"), preferences.getString("pass"));

    uint32_t wifiWaitStart = millis();
    while (WiFi.status() != WL_CONNECTED && (uint32_t)(millis() - wifiWaitStart) < WIFI_INITIAL_CONNECT_TIMEOUT_MS)
    {
      delay(200);
    }

    configureBotProxy();
    bot.setToken(preferences.getString("token"));
    bot.setTimeout(BOT_RESPONSE_TIMEOUT_MS);
    bot.setPollMode(fb::Poll::Long, BOT_LONG_POLL_MS);
    bot.attachUpdate(botUpdate);

    isBotMode = true;
    botActivateTimer = millis() + BOT_ACTIVATE_DELAY_MS;
    wifiReconnectTimer = millis() + WIFI_RECONNECT_INTERVAL_MS;

    xTaskCreatePinnedToCore(buttonTask, "buttonTask", 2048, nullptr, 2, nullptr, 0);

    if (WiFi.status() == WL_CONNECTED)
    {
      bootLogSent = true;
      logToChat("Устройство перезагружено", "Бот");
    }
  }
}

void loop()
{
  if (needRestart && (int32_t)(millis() - restartTimer) >= 0)
  {
    preferences.end();
    ESP.restart();
  }

  if (pendingBlink)
  {
    pendingBlink = false;
    blink(CRGB((uint32_t)pendingBlinkColor));
  }

  if (needLedToShutoff && (int32_t)(millis() - blinkTimer) >= 0)
  {
    leds[0] = CRGB::Black;
    FastLED.show();
    needLedToShutoff = false;
  }

  if (!isBotActive && (int32_t)(millis() - botActivateTimer) >= 0)
  {
    isBotActive = true;
  }

  if (isBotMode)
  {
    if (WiFi.status() == WL_CONNECTED)
    {
      bot.setOnline(true);
      if (!bootLogSent)
      {
        bootLogSent = true;
        logToChat("Устройство перезагружено", "Бот");
      }
      while (pendingButtonLogs > 0)
      {
        pendingButtonLogs--;
        logToChat("Открыто/Закрыто", "Кнопка");
      }
    }
    else
    {
      bot.setOnline(false);
      if ((int32_t)(millis() - wifiReconnectTimer) >= 0)
      {
        wifiReconnectTimer = millis() + WIFI_RECONNECT_INTERVAL_MS;
        WiFi.reconnect();
      }
    }
    bot.tick();
  }
}
