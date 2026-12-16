#pragma once
#include <Arduino.h>
#include <GyverHTTP.h>

#include "bot_config.h"
#include "packet.h"

namespace fb {

class Http {
   public:
    Http(Client& client) : http(client, TELEGRAM_HOST, TELEGRAM_PORT) {}

    // установить proxy по домену или строковому IP
    void setProxy(const char* host, uint16_t port, bool useTls = true) {
        if (!host || !host[0]) {
            clearProxy();
            return;
        }
        _proxyHost = host;
        _proxyHost.trim();
        if (!_proxyHost.length()) {
            clearProxy();
            return;
        }
        _updateHostHeader(_proxyHost, port, useTls);
        http.setHost(_proxyHost.c_str(), port);
    }

    // установить proxy по String
    void setProxy(const String& host, uint16_t port, bool useTls = true) {
        setProxy(host.c_str(), port, useTls);
    }

    // установить proxy по IPAddress
    void setProxy(const IPAddress& ip, uint16_t port, bool useTls = true) {
        _proxyHost = ip.toString();
        _updateHostHeader(_proxyHost, port, useTls);
        http.setHost(ip, port);
    }

    // установить префикс пути для reverse-прокси (например, "/tg-secret")
    void setProxyPath(const String& path) {
        _proxyPath = path;
        _proxyPath.trim();
        while (_proxyPath.endsWith("/")) {
            _proxyPath.remove(_proxyPath.length() - 1);
        }
        if (_proxyPath.length() && _proxyPath.charAt(0) != '/') {
            _proxyPath = '/' + _proxyPath;
        }
    }

    // установить значение заголовка Authorization (например, "Basic ...")
    void setProxyAuth(const String& authHeaderValue) {
        _proxyAuth = authHeaderValue;
        _proxyAuth.trim();
    }

    // принудительно закрывать TCP/TLS-соединение после каждого запроса
    void setConnectionClose(bool close) {
        _connectionClose = close;
    }

    // удалить proxy
    void clearProxy() {
        _proxyHost = "";
        _hostHeader = "";
        _proxyPath = "";
        _proxyAuth = "";
        _connectionClose = false;
        http.setHost(TELEGRAM_HOST, TELEGRAM_PORT);
    }

    Packet::RequestOptions getRequestOptions() const {
        Packet::RequestOptions opt;
        opt.host = _hostHeader.length() ? _hostHeader.c_str() : TELEGRAM_HOST;
        opt.pathPrefix = _proxyPath.c_str();
        opt.authHeader = _proxyAuth.c_str();
        opt.connectionClose = _connectionClose;
        return opt;
    }

   protected:
    ghttp::Client http;
    String _proxyHost;
    String _hostHeader;
    String _proxyPath;
    String _proxyAuth;
    bool _connectionClose = false;

    void _updateHostHeader(const String& host, uint16_t port, bool useTls) {
        uint16_t defaultPort = useTls ? 443 : 80;
        if (port == defaultPort) {
            _hostHeader = host;
        } else {
            _hostHeader = host;
            _hostHeader += ':';
            _hostHeader += port;
        }
    }
};

}  // namespace fb
