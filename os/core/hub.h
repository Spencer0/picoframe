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
void hub_poll(uint64_t now, int watched, int settings); // which app shows: Code, Settings

// A newer version of the system, for Settings. Every push to the repository is built there.
enum { UP_UNKNOWN, UP_CURRENT, UP_READY, UP_COMING, UP_STARTING, UP_FAILED };
int hub_version(void);                   // of the system that runs
int hub_newest(const char **title);      // the number of the newest, and what is new in it, or why it did not come
int hub_state(void);
void hub_check(uint64_t now);            // Settings opens
void hub_update(void);                   // fetch it and start it
