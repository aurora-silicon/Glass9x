#ifndef G9X_BRIDGE_H
#define G9X_BRIDGE_H

#define BRIDGE_POLL_PENDING      0
#define BRIDGE_POLL_LIST         2
#define BRIDGE_POLL_STATUS       3
#define BRIDGE_POLL_ERR_IO      -1
#define BRIDGE_POLL_ERR_TIMEOUT -2

int bridge_open(void);
int bridge_send(int op, int x, int y, const char *text);
int bridge_poll(char *generation, char *status, char *networks);
void bridge_close(void);

#endif
