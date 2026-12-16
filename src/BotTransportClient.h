#pragma once

#include <Arduino.h>
#include <Client.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>

enum class ProxyMode : uint8_t {
    Direct = 0,          // Direct HTTPS to api.telegram.org:443
    HttpsReverse = 1,    // HTTPS Reverse Proxy (custom domain/IP, TLS SNI = proxyHost)
    HttpReverseLan = 2,  // Plain HTTP Reverse Proxy (for local LAN relay, no TLS)
};

// Client wrapper switching between TLS (WiFiClientSecure) and plain TCP (WiFiClient)
// with bounded connect/handshake timeouts so TSPU drops do not hang indefinitely.
class BotTransportClient : public Client {
   public:
    BotTransportClient() {
        _tlsClient.setInsecure();
        setConnectTimeoutMs(_connectTimeoutMs);
    }

    void setUseTls(bool useTls) {
        if (_useTls == useTls) return;
        stop();
        _useTls = useTls;
    }

    bool getUseTls() const {
        return _useTls;
    }

    void setConnectTimeoutMs(int32_t timeoutMs) {
        _connectTimeoutMs = (timeoutMs > 0) ? timeoutMs : 1000;
        uint32_t sec = (uint32_t)((_connectTimeoutMs + 999) / 1000);
        if (sec == 0) sec = 1;
        _tlsClient.setTimeout(sec);
        _tlsClient.setHandshakeTimeout(sec);
        _plainClient.setTimeout(sec);
    }

    int connect(IPAddress ip, uint16_t port) override {
        return _useTls ? _tlsClient.connect(ip, port, _connectTimeoutMs)
                       : _plainClient.connect(ip, port, _connectTimeoutMs);
    }

    int connect(const char* host, uint16_t port) override {
        return _useTls ? _tlsClient.connect(host, port, _connectTimeoutMs)
                       : _plainClient.connect(host, port, _connectTimeoutMs);
    }

    size_t write(uint8_t data) override {
        return _activeClient().write(data);
    }

    size_t write(const uint8_t* buf, size_t size) override {
        return _activeClient().write(buf, size);
    }

    int available() override {
        return _activeClient().available();
    }

    int read() override {
        return _activeClient().read();
    }

    int read(uint8_t* buf, size_t size) override {
        return _activeClient().read(buf, size);
    }

    int peek() override {
        return _activeClient().peek();
    }

    void flush() override {
        _activeClient().flush();
    }

    void stop() override {
        _tlsClient.stop();
        _plainClient.stop();
    }

    uint8_t connected() override {
        return _activeClient().connected();
    }

    operator bool() override {
        return static_cast<bool>(_activeClient());
    }

    using Print::write;

   private:
    WiFiClientSecure _tlsClient;
    WiFiClient _plainClient;
    bool _useTls = true;
    int32_t _connectTimeoutMs = 6000;

    Client& _activeClient() {
        return _useTls ? static_cast<Client&>(_tlsClient) : static_cast<Client&>(_plainClient);
    }
};
