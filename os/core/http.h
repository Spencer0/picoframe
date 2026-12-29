// Fetching things from the web. One at a time: a new request ends the one before.
#pragma once
enum { HTTP_BUSY, HTTP_DONE, HTTP_FAILED };
typedef struct { const char *name, *value; } Head; // one more line for the top of a request

int http_get(const char *url);                     // a number to ask about it with
int http_ask(const char *method, const char *url, const Head *heads, int count, const char *body, int len); // body must stay until it is done
int http_state(int id);                            // does the work, so call it often
int http_idle(void);                               // 1 if nothing is being fetched
extern char http_body[];                           // what came, ends with a 0
extern int http_size, http_status;                 // http_status: 200 is good
extern const char *http_why;                       // why it failed
extern char http_url[512];                         // where it came from in the end
extern char http_type[64];
int url_join(const char *base, const char *to, char *out, int size); // a link on a page: where does it lead? 0 if nowhere we can go
