// Asking Claude through GitHub: a request becomes an issue in our repository, Claude Code works on
// it there, and what it says comes back as comments. A finished system is fetched and started.
#pragma once
#include <stdint.h>

int hub_busy(void);                // 1 while Claude works on something, or a new version comes in
int hub_ready(void);               // 1 if there is a key to GitHub
void hub_key(const char *key);     // a new one; "" forgets it
void hub_repo(const char *name);   // owner/name
const char *hub_repo_name(void);
void hub_open(void);               // the Code app opens: show the conversation we were in
void hub_ask(const char *text);
void hub_new(void);                // the next request starts a new conversation
void hub_stop(void);
void hub_latest(void);             // fetch and start the newest build
void hub_poll(uint64_t now, int watched); // watched: 1 while the Code app shows
