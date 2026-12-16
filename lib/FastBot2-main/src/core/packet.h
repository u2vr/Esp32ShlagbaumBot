#pragma once
#include <Arduino.h>
#include <GSON.h>

#include "Multipart.h"
#include "bot_config.h"

#define FB_BOUNDARY "---------FAST_BOT2"

namespace fb {

struct RequestOptions {
    const char* host = TELEGRAM_HOST;
    const char* pathPrefix = "";
    const char* authHeader = "";
    bool connectionClose = false;
};

class Packet : public gson::string {
    enum class Type : uint8_t {
        Json,
        File,
        Raw,
        FileGet,
    };

   public:
    using RequestOptions = fb::RequestOptions;

    Packet() : gson::string(200) {}

#ifndef FB_NO_FILE
    // отправка файла через multipart/form-data
    Packet(const Multipart& multipart, const String& token) : gson::string(200), _token(&token), _cmd(multipart.getCmd()) {
        this->multipart = &multipart;
        escapeDefault(false);

        if (multipart.isFile()) {
            _type = Type::File;
            s += '?';
        } else {
            _type = Type::Json;
            gson::string::beginObj();
        }
    }
#endif
    // команда с JSON пакетом
    Packet(const __FlashStringHelper* cmd, const String& token) : gson::string(200), _token(&token), _cmd(cmd) {
        _type = Type::Json;
        escapeDefault(false);
        gson::string::beginObj();
    }

    // команда с внешним JSON пакетом
    Packet(const __FlashStringHelper* cmd, const String& token, const String& json) : gson::string(200), _token(&token), _cmd(cmd) {
        _type = Type::Raw;
        escapeDefault(false);
        if (json.length()) {
            bool noBrackets = (json.charAt(0) != '{');
            if (noBrackets) s += '{';
            s += json;
            if (noBrackets) s += '}';
        }
    }

    // запрос на скачивание файла вида /file/bot.../<path>
    Packet(const su::Text& path, const String& token) : gson::string(200), _token(&token) {
        _type = Type::FileGet;
        path.addString(_filePath);
    }

    // query string
    void beginQS(const __FlashStringHelper* key) {
        if (_qs_first) _qs_first = 0;
        else s += '&';
        addTextRaw(key);
        s += '=';
    }

    void addQS(const __FlashStringHelper* key, const su::Value& value) {
        beginQS(key);
        addTextRaw(value);
    }

    // print
    void printTo(Print& p, const RequestOptions& opt = RequestOptions()) {
        switch (_type) {
#ifndef FB_NO_FILE
            case Type::File: {
                su::Text formName = multipart->getFormName();
                su::Text fileName = multipart->getFileName();
                size_t len = multipart->length();

                len += su::SL("--" FB_BOUNDARY "\r\n");
                len += su::SL("Content-Disposition: form-data; name=\"") + formName.length() + su::SL("\"; filename=\"") + fileName.length() + su::SL("\"\r\n\r\n");
                len += su::SL("\r\n--" FB_BOUNDARY "--");

                String head;
                head.reserve(256 + s.length());
                _appendPostTarget(head, opt);
                head += s;
                _appendCommonHeaders(head, opt);
                head += F("Content-Type: multipart/form-data; boundary=" FB_BOUNDARY "\r\nContent-Length: ");
                head += len;
                head += F("\r\n\r\n--" FB_BOUNDARY "\r\nContent-Disposition: form-data; name=\"");
                formName.addString(head);
                head += F("\"; filename=\"");
                fileName.addString(head);
                head += F("\"\r\n\r\n");

                p.print(head);
                multipart->printTo(p);
                p.print(F("\r\n--" FB_BOUNDARY "--"));
            } break;
#endif

            case Type::Json: {
                gson::string::endObj();
                gson::string::end();

                String req;
                req.reserve(192 + s.length());
                _appendPostTarget(req, opt);
                _appendCommonHeaders(req, opt);
                _appendJsonHeaders(req, s.length());
                req += s;

                p.print(req);
            } break;

            case Type::Raw: {
                String req;
                req.reserve(192 + s.length());
                _appendPostTarget(req, opt);
                _appendCommonHeaders(req, opt);
                if (s.length()) {
                    _appendJsonHeaders(req, s.length());
                    req += s;
                } else {
                    req += F("\r\n");
                }

                p.print(req);
            } break;

            case Type::FileGet: {
                String req;
                req.reserve(192 + _filePath.length());
                req += F("GET ");
                if (opt.pathPrefix && opt.pathPrefix[0]) req += opt.pathPrefix;
                req += F("/file/bot");
                if (_token) req += *_token;
                req += '/';
                req += _filePath;
                _appendCommonHeaders(req, opt);
                req += F("\r\n");

                p.print(req);
            } break;

            default:
                break;
        }
    }

#ifndef FB_NO_FILE
    const Multipart* multipart = nullptr;
#endif

   private:
    Type _type = Type::Json;
    bool _qs_first = 1;
    const String* _token = nullptr;
    const __FlashStringHelper* _cmd = nullptr;
    String _filePath;

    void _appendPostTarget(String& out, const RequestOptions& opt) const {
        out += F("POST ");
        if (opt.pathPrefix && opt.pathPrefix[0]) out += opt.pathPrefix;
        out += F("/bot");
        if (_token) out += *_token;
        out += '/';
        if (_cmd) out += _cmd;
    }

    void _appendCommonHeaders(String& out, const RequestOptions& opt) const {
        out += F(" HTTP/1.1\r\nHost: ");
        out += (opt.host && opt.host[0]) ? opt.host : TELEGRAM_HOST;
        out += F("\r\nCache-Control: no-cache\r\n");
        if (opt.authHeader && opt.authHeader[0]) {
            out += F("Authorization: ");
            out += opt.authHeader;
            out += F("\r\n");
        }
        if (opt.connectionClose) {
            out += F("Connection: close\r\n");
        }
    }

    void _appendJsonHeaders(String& out, size_t contentLength) const {
        out += F("Content-Type: application/json\r\nContent-Length: ");
        out += contentLength;
        out += F("\r\n\r\n");
    }
};

}  // namespace fb
