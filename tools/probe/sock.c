#include <exec/types.h>
#include <proto/exec.h>
#if __has_include(<proto/bsdsocket.h>)
#include <proto/bsdsocket.h>
#else
#include <proto/socket.h>
#endif
#include <sys/socket.h>
#include <netinet/in.h>
#include <netdb.h>
void probe_connect(void) { connect(0, 0, 0); }
void probe_send(void) { send(0, 0, 0, 0); }
void probe_wait(void) { WaitSelect(0, 0, 0, 0, 0, 0); }
void probe_ghbn(void) { gethostbyname(0); }
