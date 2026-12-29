// Reading JSON where it lies, without taking it apart first. Damaged text gives nothing, never a crash.
#include "json.h"

const char *json_blank(const char *s) {
    while (*s == ' ' || *s == '\n' || *s == '\r' || *s == '\t') s++;
    return s;
}

static const char *after_string(const char *s) { // s is at its first quote
    for (s++; *s && *s != '"'; s++) if (*s == '\\' && s[1]) s++;
    return *s ? s + 1 : s;
}

const char *json_after(const char *s) {
    int depth = 0;
    s = json_blank(s);
    do {
        if (*s == '"') { s = after_string(s); continue; }
        if (*s == '{' || *s == '[') depth++;
        if (*s == '}' || *s == ']') { if (!depth) return s; depth--; }
        if (*s == ',' && !depth) return s;
        if (*s) s++;
    } while (*s && (depth || (*s != ',' && *s != '}' && *s != ']')));
    return s;
}

const char *json_member(const char *s, const char *name) { // of the object at s; 0 if it has none
    s = json_blank(s);
    if (*s++ != '{') return 0;
    while (*(s = json_blank(s)) == '"') {
        const char *key = s + 1;
        s = json_blank(after_string(s));
        if (*s++ != ':') return 0;
        s = json_blank(s);
        int n = 0;
        while (name[n] && key[n] == name[n]) n++;
        if (!name[n] && key[n] == '"') return s;
        s = json_blank(json_after(s));
        if (*s == ',') s++;
    }
    return 0;
}

int json_text(const char *s, char *out, int size) { // the string at s, as plain letters
    int n = 0;
    if (s && *s == '"') for (s++; *s && *s != '"' && n < size - 1; s++) {
        char c = *s;
        if (c == '\\') {
            c = *++s;
            if (c == 'u') {
                uint32_t v = 0;
                for (int i = 0; i < 4 && s[1]; i++) {
                    char d = *++s;
                    v = v * 16 + (uint32_t)(d <= '9' ? d - '0' : (d | 32) - 'a' + 10);
                }
                c = v < 128 ? (char)v : v == 0x2019 || v == 0x2018 ? '\'' : v == 0x201c || v == 0x201d ? '"' : v == 0x2013 || v == 0x2014 ? '-' : '?';
            } else c = c == 'n' ? '\n' : c == 't' ? ' ' : c == 'r' ? 0 : c;
            if (!*s) break;
        }
        if ((c >= ' ' && c < 127) || c == '\n') out[n++] = c;
        else if ((unsigned char)c == 0xe2 && (unsigned char)s[1] == 0x80 && s[2]) { // curly quotes, and dashes
            unsigned char k = (unsigned char)s[2];
            out[n++] = k == 0x98 || k == 0x99 ? '\'' : k == 0x9c || k == 0x9d ? '"' : '-';
        } else if ((unsigned char)c >= 0xc0) out[n++] = (unsigned char)c == 0xe2 ? '-' : '?'; // the rest of the letter follows, and is dropped
    }
    out[n] = 0;
    return n;
}

uint64_t json_number(const char *s) {
    uint64_t v = 0;
    while (s && *s >= '0' && *s <= '9') v = v * 10 + (uint64_t)(*s++ - '0');
    return v;
}

int json_pair(const char **at, const char **name, const char **value) {
    const char *s = json_blank(*at);
    if (*s == ',') s = json_blank(s + 1);
    if (*s != '"') return 0;
    *name = s + 1;
    s = json_blank(after_string(s));
    if (*s++ != ':') return 0;
    *value = json_blank(s);
    *at = json_after(s);
    return 1;
}
