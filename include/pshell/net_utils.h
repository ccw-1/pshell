#ifndef PSHELL_NET_UTILS_H
#define PSHELL_NET_UTILS_H

#include <fcntl.h>
#include <unistd.h>

/**
 * Socket helpers shared by the HTTP and the control-socket servers.
 */

/* An accepted socket inherits O_NONBLOCK from a non-blocking listener on
 * macOS and the BSDs; Linux does not propagate the flag. Both connection
 * handlers read the request before answering and bound that read with
 * SO_RCVTIMEO, so the descriptor must be blocking. */
static inline void accepted_socket_set_blocking(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0 && (flags & O_NONBLOCK)) {
        fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
    }
}

#endif
