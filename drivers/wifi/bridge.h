#ifndef G9X_BRIDGE_H
#define G9X_BRIDGE_H

int bridge_open(void);
int bridge_send(int op, int x, int y, const char *text);
int bridge_poll(char *generation, char *status, char *networks);
void bridge_close(void);

#endif
