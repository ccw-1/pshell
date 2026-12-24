#include "pshell/logger.h"
#include "pshell/config.h"
#include "pshell/version.h"
#include "pshell/pty_posix.h"
#include "pshell/process_spawn.h"
#include "pshell/io_multiplexer.h"
#include "pshell/http_server.h"
#include "pshell/rest_api.h"
#include "pshell/socket_server.h"
#include "pshell/json_simple.h"
#include "pshell/session.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <errno.h>
#include <stdbool.h>

#define DEFAULT_CONFIG_FILE "/etc/pshell/pshell.conf"
#define DEFAULT_PID_FILE "/var/run/pshell.pid"

/* Global state */
static volatile sig_atomic_t g_running = 1;
static config_t *g_config = NULL;
static io_multiplexer_t *g_mux = NULL;
static http_server_t *g_http_server = NULL;
static rest_api_t *g_rest_api = NULL;
static socket_server_t *g_socket_server = NULL;
static session_manager_t *g_session_mgr = NULL;
static char g_default_shell[256] = "/bin/sh";

/* Get default shell from configuration (non-static for external use) */
const char* get_default_shell(void) {
    return g_default_shell;
}

/* HTTP server event callback */
static void http_server_callback(int fd, io_event_type_t events, void *user_data) {
    (void)fd;
    (void)events;
    http_server_t *server = (http_server_t*)user_data;
    http_server_handle_connection(server);
}

/* Socket server event callback */
static void socket_server_callback(int fd, io_event_type_t events, void *user_data) {
    (void)fd;
    (void)events;
    socket_server_t *server = (socket_server_t*)user_data;
    socket_server_handle_connection(server);
}

/* Socket protocol handler (implemented in socket_protocol.c) */
extern void socket_protocol_handler(socket_connection_t *conn, const char *message, void *user_data);

/* Export default shell getter for REST API and socket protocol */
extern const char* get_default_shell(void);

/* Signal handler */
static void signal_handler(int sig) {
    switch (sig) {
        case SIGTERM:
        case SIGINT:
            /* CRITICAL: Do NOT call log_info() or any non-async-signal-safe functions here!
             * Calling log_info() from signal handler causes deadlock if signal interrupts
             * another log_info() call (logger mutex already held by interrupted thread).
             * Only set flags and use async-signal-safe functions like write().
             *
             * g_running is a volatile sig_atomic_t; the main loop polls it every
             * io_multiplexer_run() iteration (1s timeout), so setting the flag is
             * sufficient to begin a clean shutdown. We must NOT call
             * io_multiplexer_stop() here: it calls log_debug(), which is not
             * async-signal-safe and can deadlock if the signal lands inside the logger. */
            g_running = 0;
            break;
        case SIGHUP:
            /* Same rule: no log_info() in signal handlers */
            // TODO: Implement config reload
            break;
        default:
            break;
    }
}

/* SIGCHLD handler: reap zombie children (async-signal-safe) */
static void sigchld_handler(int sig) {
    (void)sig;
    int saved_errno = errno;
    while (waitpid(-1, NULL, WNOHANG) > 0) {
        /* Reap all available zombies */
    }
    errno = saved_errno;
}

/* Setup signal handlers */
static bool setup_signals(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = signal_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;

    if (sigaction(SIGTERM, &sa, NULL) < 0 ||
        sigaction(SIGINT, &sa, NULL) < 0 ||
        sigaction(SIGHUP, &sa, NULL) < 0) {
        fprintf(stderr, "Failed to setup signal handlers: %s\n", strerror(errno));
        return false;
    }

    /* Install SIGCHLD handler for zombie reaping */
    struct sigaction sa_chld;
    memset(&sa_chld, 0, sizeof(sa_chld));
    sa_chld.sa_handler = sigchld_handler;
    sigemptyset(&sa_chld.sa_mask);
    sa_chld.sa_flags = SA_RESTART | SA_NOCLDSTOP;
    if (sigaction(SIGCHLD, &sa_chld, NULL) < 0) {
        fprintf(stderr, "Failed to setup SIGCHLD handler: %s\n", strerror(errno));
        return false;
    }

    // Ignore SIGPIPE
    signal(SIGPIPE, SIG_IGN);

    return true;
}

/* Write PID file */
static bool write_pid_file(const char *pid_file) {
    FILE *fp = fopen(pid_file, "w");
    if (!fp) {
        fprintf(stderr, "Failed to create PID file %s: %s\n",
                pid_file, strerror(errno));
        return false;
    }
    
    fprintf(fp, "%d\n", getpid());
    fclose(fp);
    
    return true;
}

/* Remove PID file */
static void remove_pid_file(const char *pid_file) {
    unlink(pid_file);
}

/* Daemonize process */
static bool daemonize(void) {
    pid_t pid = fork();
    
    if (pid < 0) {
        fprintf(stderr, "Fork failed: %s\n", strerror(errno));
        return false;
    }
    
    if (pid > 0) {
        // Parent process exits
        exit(0);
    }
    
    // Child process continues
    
    // Create new session
    if (setsid() < 0) {
        fprintf(stderr, "setsid failed: %s\n", strerror(errno));
        return false;
    }
    
    // Change working directory to root
    if (chdir("/") < 0) {
        fprintf(stderr, "chdir failed: %s\n", strerror(errno));
        return false;
    }
    
    // Close standard file descriptors
    close(STDIN_FILENO);
    close(STDOUT_FILENO);
    close(STDERR_FILENO);

    // Reopen to /dev/null (with proper error handling)
    int fd = open("/dev/null", O_RDWR);
    if (fd < 0) {
        return false;
    }
    dup2(fd, STDIN_FILENO);
    dup2(fd, STDOUT_FILENO);
    dup2(fd, STDERR_FILENO);
    if (fd > STDERR_FILENO) close(fd);

    return true;
}

/* Print usage */
static void print_usage(const char *prog) {
    printf("Usage: %s [OPTIONS]\n", prog);
    printf("\n");
    printf("Options:\n");
    printf("  -c FILE    Configuration file (default: %s)\n", DEFAULT_CONFIG_FILE);
    printf("  -f         Run in foreground (don't daemonize)\n");
    printf("  -h         Show this help message\n");
    printf("  -v         Show version information\n");
    printf("\n");
}

/* Print version */
static void print_version(void) {
    printf("pshell version %s (%s)\n", PSHELL_VERSION_STRING, PSHELL_BUILD_INFO);
    printf("Portable Programmable Shell with REST API\n");
}

/* Main entry point */
int main(int argc, char **argv) {
    /* Use write() instead of fprintf() to avoid buffering issues */
    
    const char *config_file = DEFAULT_CONFIG_FILE;
    bool foreground = false;
    
    
    // Parse command line arguments
    int opt;
    while ((opt = getopt(argc, argv, "c:fhv")) != -1) {
        switch (opt) {
            case 'c':
                config_file = optarg;
                break;
            case 'f':
                foreground = true;
                break;
            case 'h':
                print_usage(argv[0]);
                return 0;
            case 'v':
                print_version();
                return 0;
            default:
                print_usage(argv[0]);
                return 1;
        }
    }
    
    // Load configuration
    g_config = config_load(config_file);
    if (!g_config) {
        fprintf(stderr, "Failed to load configuration from %s\n", config_file);
        fprintf(stderr, "Using default configuration\n");
    }
    
    // Get configuration values (handle NULL config gracefully)
    const char *pid_file = g_config ? config_get_string(g_config, "daemon", "pid_file", DEFAULT_PID_FILE) : DEFAULT_PID_FILE;
    const char *log_file = g_config ? config_get_string(g_config, "daemon", "log_file", "/var/log/pshell.log") : "/var/log/pshell.log";
    const char *log_level_str = g_config ? config_get_string(g_config, "daemon", "log_level", "info") : "info";
    bool use_syslog = g_config ? config_get_bool(g_config, "daemon", "use_syslog", true) : true;
    
    
    // Get default shell for sessions (copy to static buffer to avoid dangling pointer)
    const char *shell_config = g_config ? config_get_string(g_config, "sessions", "default_shell", "/bin/sh") : "/bin/sh";
    strncpy(g_default_shell, shell_config, sizeof(g_default_shell) - 1);
    g_default_shell[sizeof(g_default_shell) - 1] = '\0';
    
    
    log_level_t log_level = logger_string_to_level(log_level_str);
    
    
    // Initialize logger (before daemonizing so we can see errors)
    if (!logger_init(log_file, use_syslog, log_level)) {
        fprintf(stderr, "Failed to initialize logger\n");
        config_free(g_config);
        return 1;
    }
    
    log_info("Starting pshell daemon...");
    log_info("Configuration file: %s", config_file);
    log_info("PID file: %s", pid_file);
    log_info("Log file: %s", log_file);
    log_info("Log level: %s", log_level_str);
    
    // Setup signal handlers
    if (!setup_signals()) {
        log_error("Failed to setup signal handlers");
        logger_shutdown();
        config_free(g_config);
        return 1;
    }
    
    // Daemonize if not in foreground mode
    if (!foreground) {
        log_info("Daemonizing...");
        if (!daemonize()) {
            log_error("Failed to daemonize");
            logger_shutdown();
            config_free(g_config);
            return 1;
        }
    }
    
    // Write PID file
    if (!write_pid_file(pid_file)) {
        log_error("Failed to write PID file");
        logger_shutdown();
        config_free(g_config);
        return 1;
    }
    
    log_info("pshell daemon started (PID: %d)", getpid());
    
    // Create I/O multiplexer
    g_mux = io_multiplexer_create();
    if (!g_mux) {
        log_error("Failed to create I/O multiplexer");
        remove_pid_file(pid_file);
        logger_shutdown();
        config_free(g_config);
        return 1;
    }
    
    // Initialize HTTP server (if enabled)
    bool http_enabled = config_get_bool(g_config, "http", "enabled", false);
    
    if (http_enabled) {
        const char *bind_addr = config_get_string(g_config, "http", "bind_address", "127.0.0.1");
        int http_port = config_get_int(g_config, "http", "port", 8080);
        
        g_http_server = http_server_create(bind_addr, http_port);
        if (!g_http_server) {
            log_error("Failed to create HTTP server");
            io_multiplexer_destroy(g_mux);
            remove_pid_file(pid_file);
            logger_shutdown();
            config_free(g_config);
            return 1;
        }
        
        /* Set static file directory for web interface */
        const char *static_dir = config_get_string(g_config, "http", "static_dir", "web");
        http_server_set_static_dir(g_http_server, static_dir);
        log_info("Static files directory: %s", static_dir);
    } else {
        log_info("HTTP server disabled in configuration");
    }

    // Initialize session manager (needed for both HTTP and socket)
    int max_sessions = config_get_int(g_config, "sessions", "max_sessions", 50);
    g_session_mgr = session_manager_create(max_sessions, g_mux);
    if (!g_session_mgr) {
        log_error("Failed to create session manager");
        if (g_http_server) http_server_destroy(g_http_server);
        io_multiplexer_destroy(g_mux);
        remove_pid_file(pid_file);
        logger_shutdown();
        config_free(g_config);
        return 1;
    }
    int max_attach = config_get_int(g_config, "sessions", "max_attach",
                                    SESSION_DEFAULT_MAX_ATTACH);
    if (!session_manager_set_max_attach(g_session_mgr, max_attach)) {
        log_warn("Using default max_attach=%d", SESSION_DEFAULT_MAX_ATTACH);
        max_attach = SESSION_DEFAULT_MAX_ATTACH;
    }
    log_info("Session manager initialized (max_sessions=%d, max_attach=%d)",
             max_sessions, max_attach);
    
    // Initialize REST API and start HTTP server (if enabled)
    if (http_enabled && g_http_server) {
        // Initialize REST API with session manager
        g_rest_api = rest_api_create(g_http_server, g_session_mgr);
        if (!g_rest_api) {
            log_error("Failed to create REST API");
            session_manager_destroy(g_session_mgr);
            http_server_destroy(g_http_server);
            io_multiplexer_destroy(g_mux);
            remove_pid_file(pid_file);
            logger_shutdown();
            config_free(g_config);
            return 1;
        }
        
        // Configure API key authentication. Documented form:
        //   [auth] enabled = true / api_keys = key1,key2
        // Legacy form still honored:
        //   [http] api_key = key
        bool auth_enabled = config_get_bool(g_config, "auth", "enabled", false);
        const char *auth_keys = config_get_string(g_config, "auth", "api_keys", NULL);
        const char *http_api_key = config_get_string(g_config, "http", "api_key", NULL);
        
        const char *api_key = NULL;
        if (auth_enabled) {
            api_key = auth_keys;
            if (!api_key || !*api_key) {
                // Fail closed: the operator asked for auth but no key exists
                log_error("[auth] enabled = true but no [auth] api_keys configured; "
                          "refusing to start HTTP server");
                rest_api_destroy(g_rest_api);
                http_server_destroy(g_http_server);
                session_manager_destroy(g_session_mgr);
                io_multiplexer_destroy(g_mux);
                remove_pid_file(pid_file);
                logger_shutdown();
                config_free(g_config);
                return 1;
            }
        } else if (auth_keys && *auth_keys) {
            // Keys present without enabled flag: honor them (explicit config wins)
            api_key = auth_keys;
        } else if (http_api_key && *http_api_key) {
            api_key = http_api_key;
        }
        
        if (api_key) {
            rest_api_set_key(g_rest_api, api_key);
            log_info("API key authentication enabled");
        } else {
            log_warn("HTTP API authentication DISABLED (no [auth] api_keys or "
                        "[http] api_key configured); all REST endpoints are open");
        }
        
        // Register REST API routes
        if (!rest_api_register_routes(g_rest_api)) {
            log_error("Failed to register REST API routes");
            rest_api_destroy(g_rest_api);
            http_server_destroy(g_http_server);
            session_manager_destroy(g_session_mgr);
            io_multiplexer_destroy(g_mux);
            remove_pid_file(pid_file);
            logger_shutdown();
            config_free(g_config);
            return 1;
        }
        
        
        // Start HTTP server
        if (!http_server_start(g_http_server)) {
            log_error("Failed to start HTTP server");
            rest_api_destroy(g_rest_api);
            http_server_destroy(g_http_server);
            session_manager_destroy(g_session_mgr);
            io_multiplexer_destroy(g_mux);
            remove_pid_file(pid_file);
            logger_shutdown();
            config_free(g_config);
            return 1;
        }
        
        
        // Add HTTP server to multiplexer
        int http_fd = http_server_get_fd(g_http_server);
        
        if (!io_multiplexer_add(g_mux, http_fd, IO_EVENT_READ, http_server_callback, g_http_server)) {
            log_error("Failed to add HTTP server to multiplexer");
            http_server_stop(g_http_server);
            rest_api_destroy(g_rest_api);
            http_server_destroy(g_http_server);
            session_manager_destroy(g_session_mgr);
            io_multiplexer_destroy(g_mux);
            remove_pid_file(pid_file);
            logger_shutdown();
            config_free(g_config);
            return 1;
        }
        
        const char *bind_addr = config_get_string(g_config, "http", "bind_address", "127.0.0.1");
        int http_port = config_get_int(g_config, "http", "port", 8080);
        log_info("HTTP server listening on %s:%d", bind_addr, http_port);
    }
    
    // Initialize Unix socket server
    bool socket_enabled = config_get_bool(g_config, "socket", "enabled", true);
    if (socket_enabled) {
        const char *socket_path = config_get_string(g_config, "socket", "socket_path", "/tmp/pshell.sock");
        int socket_perms = config_get_int(g_config, "socket", "socket_permissions", 0600);
        
        g_socket_server = socket_server_create(socket_path);
        if (!g_socket_server) {
            log_error("Failed to create socket server");
            http_server_stop(g_http_server);
            rest_api_destroy(g_rest_api);
            http_server_destroy(g_http_server);
            io_multiplexer_destroy(g_mux);
            remove_pid_file(pid_file);
            logger_shutdown();
            config_free(g_config);
            return 1;
        }
        
        socket_server_set_permissions(g_socket_server, socket_perms);
        socket_server_set_handler(g_socket_server, socket_protocol_handler, g_session_mgr);
        
        bool start_result = socket_server_start(g_socket_server);
        
        if (!start_result) {
            log_error("Failed to start socket server");
            socket_server_destroy(g_socket_server);
            http_server_stop(g_http_server);
            rest_api_destroy(g_rest_api);
            http_server_destroy(g_http_server);
            io_multiplexer_destroy(g_mux);
            remove_pid_file(pid_file);
            logger_shutdown();
            config_free(g_config);
            return 1;
        }
        
        // Add socket server to multiplexer
        int socket_fd = socket_server_get_fd(g_socket_server);
        
        if (!io_multiplexer_add(g_mux, socket_fd, IO_EVENT_READ, socket_server_callback, g_socket_server)) {
            log_error("Failed to add socket server to multiplexer");
            socket_server_stop(g_socket_server);
            socket_server_destroy(g_socket_server);
            http_server_stop(g_http_server);
            rest_api_destroy(g_rest_api);
            http_server_destroy(g_http_server);
            io_multiplexer_destroy(g_mux);
            remove_pid_file(pid_file);
            logger_shutdown();
            config_free(g_config);
            return 1;
        }
        
        log_info("Socket server listening on %s", socket_path);
    } else {
    }
    
    log_info("Entering main event loop...");
    
    // Main event loop
    while (g_running) {
        int ret = io_multiplexer_run(g_mux, 1000);  // 1 second timeout
        
        if (ret < 0) {
            log_error("I/O multiplexer error");
            break;
        }
        
        // Events are handled by callbacks
        // Check for dead sessions periodically
        session_manager_cleanup_dead_sessions(g_session_mgr);
        // TODO: Handle timeouts
    }
    
    log_info("Shutting down pshell daemon...");
    
    /* Teardown order matters:
     * 1. Stop the HTTP and socket servers so no new requests arrive while we
     *    tear down sessions.
     * 2. Destroy the session manager, which kills and reaps every session's
     *    child process group (otherwise children survive as orphans).
     * 3. Destroy the REST API wrapper (it references the servers/session mgr).
     * 4. Destroy the multiplexer and remaining global state. */
    if (g_http_server) {
        http_server_stop(g_http_server);
    }
    if (g_socket_server) {
        socket_server_stop(g_socket_server);
    }
    
    if (g_session_mgr) {
        session_manager_destroy(g_session_mgr);
        g_session_mgr = NULL;
    }
    
    if (g_rest_api) {
        rest_api_destroy(g_rest_api);
        g_rest_api = NULL;
    }
    if (g_http_server) {
        http_server_destroy(g_http_server);
        g_http_server = NULL;
    }
    if (g_socket_server) {
        socket_server_destroy(g_socket_server);
        g_socket_server = NULL;
    }
    
    if (g_mux) {
        io_multiplexer_destroy(g_mux);
        g_mux = NULL;
    }
    
    remove_pid_file(pid_file);
    config_free(g_config);
    g_config = NULL;
    logger_shutdown();
    
    /* Log before logger_shutdown() would be preferable, but the logger is
     * already shut down here; use stderr for the final line. */
    fprintf(stderr, "pshell daemon stopped\n");
    
    return 0;
}
