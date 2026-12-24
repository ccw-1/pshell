/*
 * socket_client.c - Unix domain socket client implementation
 */

#include "pshell/socket_client.h"
#include "pshell/logger.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <stdint.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/un.h>

int socket_client_connect(socket_client_t *client, const char *socket_path) {
    if (!client || !socket_path) {
        return -1;
    }
    
    /* Create socket */
    client->fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (client->fd < 0) {
        log_error("Failed to create socket: %s", strerror(errno));
        return -1;
    }
    
    /* Setup address */
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, socket_path, sizeof(addr.sun_path) - 1);
    
    /* Connect */
    if (connect(client->fd, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        log_error("Failed to connect to %s: %s", socket_path, strerror(errno));
        close(client->fd);
        client->fd = -1;
        return -1;
    }
    
    /* Save socket path (ensure NUL termination) */
    strncpy(client->socket_path, socket_path, sizeof(client->socket_path) - 1);
    client->socket_path[sizeof(client->socket_path) - 1] = '\0';

    /* Set receive timeout */
    struct timeval tv;
    tv.tv_sec = 60;
    tv.tv_usec = 0;
    setsockopt(client->fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    log_debug("Connected to socket: %s", socket_path);
    return 0;
}

void socket_client_disconnect(socket_client_t *client) {
    if (!client || client->fd < 0) {
        return;
    }
    
    close(client->fd);
    client->fd = -1;
    log_debug("Disconnected from socket: %s", client->socket_path);
}

/* Read a length-prefixed response into a malloc'd NUL-terminated buffer */
static int client_read_response(socket_client_t *client, char **out) {
    *out = NULL;

    uint32_t response_len_net;
    size_t len_read = 0;
    while (len_read < sizeof(response_len_net)) {
        ssize_t n = read(client->fd, (char*)&response_len_net + len_read,
                          sizeof(response_len_net) - len_read);
        if (n < 0) {
            if (errno == EINTR) continue;
            log_error("Failed to read response length: %s", strerror(errno));
            return -1;
        }
        if (n == 0) {
            log_error("Connection closed while reading response length");
            return -1;
        }
        len_read += (size_t)n;
    }

    size_t response_len = ntohl(response_len_net);

    /* Sanity cap against a corrupt length prefix (64 MiB) */
    if (response_len > 64u * 1024u * 1024u) {
        log_error("Response too large: %zu bytes", response_len);
        return -1;
    }

    char *buf = malloc(response_len + 1);
    if (!buf) {
        log_error("Out of memory for %zu byte response", response_len);
        return -1;
    }

    size_t total_read = 0;
    while (total_read < response_len) {
        ssize_t n = read(client->fd, buf + total_read, response_len - total_read);
        if (n < 0) {
            if (errno == EINTR) continue;
            log_error("Failed to read response: %s", strerror(errno));
            free(buf);
            return -1;
        }
        if (n == 0) {
            log_error("Connection closed while reading response");
            free(buf);
            return -1;
        }
        total_read += (size_t)n;
    }

    buf[total_read] = '\0';
    log_debug("Received response: %s", buf);
    *out = buf;
    return (int)total_read;
}

int socket_client_send_request_alloc(socket_client_t *client,
                                     const char *request,
                                     char **response) {
    if (!client || client->fd < 0 || !request || !response) {
        return -1;
    }
    *response = NULL;

    /* Send request length (4 bytes, network byte order) */
    size_t request_len = strlen(request);
    uint32_t len_net = htonl((uint32_t)request_len);

    size_t total = 0;
    while (total < sizeof(len_net)) {
        ssize_t w = write(client->fd, (char*)&len_net + total, sizeof(len_net) - total);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) {
            log_error("Failed to send request length: %s", strerror(errno));
            return -1;
        }
        total += (size_t)w;
    }

    total = 0;
    while (total < request_len) {
        ssize_t w = write(client->fd, request + total, request_len - total);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) {
            log_error("Failed to send request: %s", strerror(errno));
            return -1;
        }
        total += (size_t)w;
    }

    log_debug("Sent request: %s", request);
    return client_read_response(client, response);
}

int socket_client_send_request(socket_client_t *client,
                               const char *request,
                               char *response,
                               size_t response_size) {
    if (!client || client->fd < 0 || !request || !response) {
        return -1;
    }

    char *full = NULL;
    int n = socket_client_send_request_alloc(client, request, &full);
    if (n < 0) {
        return -1;
    }
    if ((size_t)n >= response_size) {
        log_error("Response too large: %zu bytes (buffer: %zu)", (size_t)n, response_size);
        free(full);
        return -1;
    }
    memcpy(response, full, (size_t)n + 1);
    free(full);
    return n;
}
