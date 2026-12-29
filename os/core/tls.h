// A secure connection (TLS 1.3), used just like plat_open and the rest. It checks that the other
// side is who we asked for, against the few authorities built in.
#pragma once
int tls_open(const char *name, int port);
int tls_state(int t); // CALL_WAIT and so on. Also does the work, so ask often
int tls_write(int t, const void *p, int n);
int tls_read(int t, void *p, int n);
void tls_close(int t);
const char *tls_why(int t); // why it failed
