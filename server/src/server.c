#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define MAX_DEVICES 256
#define MAX_EVENTS 500
#define HTTP_BUFFER 4096
#define JSON_BUFFER 262144
#define OFFLINE_AFTER_SECONDS 15
#define DEFAULT_HTTP_PORT 8080
#define DEFAULT_UDP_PORT 9000

typedef struct {
    bool used;
    bool online;
    char id[64];
    char hostname[128];
    char platform[64];
    char ip[INET_ADDRSTRLEN];
    uint64_t uptime_seconds;
    unsigned long long sequence;
    double rtt_ms;
    time_t last_seen;
} Device;

typedef struct {
    time_t timestamp;
    char type[32];
    char device_id[64];
    char hostname[128];
    char ip[INET_ADDRSTRLEN];
} Event;

static Device devices[MAX_DEVICES];
static Event events[MAX_EVENTS];
static size_t event_count = 0;
static pthread_mutex_t state_mutex = PTHREAD_MUTEX_INITIALIZER;
static volatile sig_atomic_t running = 1;
static int udp_socket_fd = -1;
static int http_socket_fd = -1;
static time_t server_started_at = 0;
static __thread char response_cors_origin[256];

static bool is_allowed_web_origin(const char *origin) {
    static const char *allowed[] = {
        "https://campusnet-nu.vercel.app",
        "https://campusnet-ghanapathfinder1.vercel.app",
        "https://campusnet-git-main-ghanapathfinder1.vercel.app"
    };
    for (size_t i = 0; i < sizeof(allowed) / sizeof(allowed[0]); ++i) {
        if (strcmp(origin, allowed[i]) == 0) return true;
    }
    return false;
}

static void set_response_origin_from_request(const char *request) {
    response_cors_origin[0] = '\0';
    const char *line = strchr(request, '\n');
    if (line == NULL) return;
    line++;
    while (*line != '\0') {
        const char *line_end = strstr(line, "\r\n");
        if (line_end == NULL) break;
        size_t line_length = (size_t)(line_end - line);
        if (line_length == 0) break;
        if (line_length > 7 && strncasecmp(line, "Origin:", 7) == 0) {
            const char *value = line + 7;
            const char *end = line_end;
            while (value < end && (*value == ' ' || *value == '\t')) value++;
            while (end > value && (end[-1] == ' ' || end[-1] == '\t')) end--;
            size_t length = (size_t)(end - value);
            if (length < sizeof(response_cors_origin)) {
                char candidate[256];
                memcpy(candidate, value, length);
                candidate[length] = '\0';
                if (is_allowed_web_origin(candidate)) {
                    memcpy(response_cors_origin, candidate, length + 1);
                }
            }
            return;
        }
        line = line_end + 2;
    }
}

static time_t wall_time(void) {
    return time(NULL);
}

static void appendf(char *buffer, size_t capacity, size_t *used,
                    const char *format, ...) {
    if (*used >= capacity) return;
    va_list args;
    va_start(args, format);
    int written = vsnprintf(buffer + *used, capacity - *used, format, args);
    va_end(args);
    if (written < 0) {
        *used = capacity;
        return;
    }
    if ((size_t)written >= capacity - *used) {
        *used = capacity;
        return;
    }
    *used += (size_t)written;
}

static void append_json_string(char *buffer, size_t capacity, size_t *used,
                               const char *value) {
    appendf(buffer, capacity, used, "\"");
    for (const unsigned char *p = (const unsigned char *)value; *p; ++p) {
        switch (*p) {
            case '"': appendf(buffer, capacity, used, "\\\""); break;
            case '\\': appendf(buffer, capacity, used, "\\\\"); break;
            case '\b': appendf(buffer, capacity, used, "\\b"); break;
            case '\f': appendf(buffer, capacity, used, "\\f"); break;
            case '\n': appendf(buffer, capacity, used, "\\n"); break;
            case '\r': appendf(buffer, capacity, used, "\\r"); break;
            case '\t': appendf(buffer, capacity, used, "\\t"); break;
            default:
                if (*p < 0x20) appendf(buffer, capacity, used, "\\u%04x", *p);
                else appendf(buffer, capacity, used, "%c", *p);
        }
    }
    appendf(buffer, capacity, used, "\"");
}

static void record_event_locked(const char *type, const Device *device) {
    if (event_count == MAX_EVENTS) {
        memmove(&events[0], &events[1], (MAX_EVENTS - 1) * sizeof(Event));
        event_count--;
    }

    Event *event = &events[event_count++];
    memset(event, 0, sizeof(*event));
    event->timestamp = wall_time();
    snprintf(event->type, sizeof(event->type), "%s", type);
    snprintf(event->device_id, sizeof(event->device_id), "%s", device->id);
    snprintf(event->hostname, sizeof(event->hostname), "%s", device->hostname);
    snprintf(event->ip, sizeof(event->ip), "%s", device->ip);
}

static Device *find_device_locked(const char *id) {
    for (size_t i = 0; i < MAX_DEVICES; ++i) {
        if (devices[i].used && strcmp(devices[i].id, id) == 0) return &devices[i];
    }
    return NULL;
}

static Device *allocate_device_locked(void) {
    for (size_t i = 0; i < MAX_DEVICES; ++i) {
        if (!devices[i].used) return &devices[i];
    }

    size_t oldest = 0;
    for (size_t i = 1; i < MAX_DEVICES; ++i) {
        if (devices[i].last_seen < devices[oldest].last_seen) oldest = i;
    }
    return &devices[oldest];
}

static bool valid_field(const char *value, size_t max_length) {
    size_t length = strlen(value);
    if (length == 0 || length >= max_length) return false;
    for (size_t i = 0; i < length; ++i) {
        unsigned char c = (unsigned char)value[i];
        if (c < 0x20 || c == 0x7f) return false;
    }
    return true;
}

static void update_device(const char *id, const char *hostname,
                          const char *platform, const char *ip,
                          uint64_t uptime, unsigned long long sequence,
                          double rtt_ms) {
    pthread_mutex_lock(&state_mutex);

    Device *device = find_device_locked(id);
    if (device == NULL) {
        device = allocate_device_locked();
        memset(device, 0, sizeof(*device));
        device->used = true;
        device->rtt_ms = -1.0;
        snprintf(device->id, sizeof(device->id), "%s", id);
        snprintf(device->hostname, sizeof(device->hostname), "%s", hostname);
        snprintf(device->platform, sizeof(device->platform), "%s", platform);
        snprintf(device->ip, sizeof(device->ip), "%s", ip);
        device->online = true;
        record_event_locked("device_online", device);
    } else if (!device->online) {
        device->online = true;
        snprintf(device->hostname, sizeof(device->hostname), "%s", hostname);
        snprintf(device->platform, sizeof(device->platform), "%s", platform);
        snprintf(device->ip, sizeof(device->ip), "%s", ip);
        record_event_locked("device_reconnected", device);
    }

    snprintf(device->hostname, sizeof(device->hostname), "%s", hostname);
    snprintf(device->platform, sizeof(device->platform), "%s", platform);
    snprintf(device->ip, sizeof(device->ip), "%s", ip);
    device->uptime_seconds = uptime;
    device->sequence = sequence;
    device->rtt_ms = rtt_ms;
    device->last_seen = wall_time();

    pthread_mutex_unlock(&state_mutex);
}

static void *udp_receiver(void *unused) {
    (void)unused;
    char packet[512];

    while (running) {
        struct sockaddr_in client;
        socklen_t client_length = sizeof(client);
        ssize_t received = recvfrom(udp_socket_fd, packet, sizeof(packet) - 1, 0,
                                    (struct sockaddr *)&client, &client_length);
        if (received < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) continue;
            if (!running || errno == EBADF || errno == EINVAL) break;
            perror("recvfrom");
            continue;
        }

        packet[received] = '\0';
        char *fields[7] = {0};
        char *save = NULL;
        char *token = strtok_r(packet, "\t\r\n", &save);
        size_t count = 0;
        while (token != NULL && count < 7) {
            fields[count++] = token;
            token = strtok_r(NULL, "\t\r\n", &save);
        }

        if (count != 7 || token != NULL || strcmp(fields[0], "CN1") != 0 ||
            !valid_field(fields[1], 64) || !valid_field(fields[2], 128) ||
            !valid_field(fields[3], 64)) {
            continue;
        }

        char *end = NULL;
        unsigned long long uptime = strtoull(fields[4], &end, 10);
        if (end == fields[4] || *end != '\0') continue;
        unsigned long long sequence = strtoull(fields[5], &end, 10);
        if (end == fields[5] || *end != '\0') continue;
        double rtt = strtod(fields[6], &end);
        if (end == fields[6] || *end != '\0' || rtt < -1.0 || rtt > 60000.0) continue;

        char ip[INET_ADDRSTRLEN] = "unknown";
        inet_ntop(AF_INET, &client.sin_addr, ip, sizeof(ip));
        update_device(fields[1], fields[2], fields[3], ip,
                      (uint64_t)uptime, sequence, rtt);

        char acknowledgement[64];
        int length = snprintf(acknowledgement, sizeof(acknowledgement),
                              "ACK\t%llu\n", sequence);
        if (length > 0) {
            (void)sendto(udp_socket_fd, acknowledgement, (size_t)length, 0,
                         (struct sockaddr *)&client, client_length);
        }
    }

    return NULL;
}

static void *offline_monitor(void *unused) {
    (void)unused;
    while (running) {
        sleep(1);
        time_t now = wall_time();
        pthread_mutex_lock(&state_mutex);
        for (size_t i = 0; i < MAX_DEVICES; ++i) {
            Device *device = &devices[i];
            if (device->used && device->online &&
                now - device->last_seen > OFFLINE_AFTER_SECONDS) {
                device->online = false;
                record_event_locked("device_offline", device);
            }
        }
        pthread_mutex_unlock(&state_mutex);
    }
    return NULL;
}

static char *make_devices_json(void) {
    char *buffer = calloc(1, JSON_BUFFER);
    if (buffer == NULL) return NULL;
    size_t used = 0;
    appendf(buffer, JSON_BUFFER, &used,
            "{\"offline_after_seconds\":%d,\"devices\":[",
            OFFLINE_AFTER_SECONDS);

    pthread_mutex_lock(&state_mutex);
    bool first = true;
    time_t now = wall_time();
    for (size_t i = 0; i < MAX_DEVICES; ++i) {
        const Device *device = &devices[i];
        if (!device->used) continue;
        if (!first) appendf(buffer, JSON_BUFFER, &used, ",");
        first = false;

        appendf(buffer, JSON_BUFFER, &used, "{\"device_id\":");
        append_json_string(buffer, JSON_BUFFER, &used, device->id);
        appendf(buffer, JSON_BUFFER, &used, ",\"hostname\":");
        append_json_string(buffer, JSON_BUFFER, &used, device->hostname);
        appendf(buffer, JSON_BUFFER, &used, ",\"platform\":");
        append_json_string(buffer, JSON_BUFFER, &used, device->platform);
        appendf(buffer, JSON_BUFFER, &used, ",\"ip\":");
        append_json_string(buffer, JSON_BUFFER, &used, device->ip);
        appendf(buffer, JSON_BUFFER, &used,
                ",\"status\":\"%s\",\"last_seen_at\":%lld,"
                "\"seconds_since_seen\":%lld,\"uptime_seconds\":%llu,"
                "\"sequence\":%llu,\"rtt_ms\":",
                device->online ? "online" : "offline",
                (long long)device->last_seen,
                (long long)(now - device->last_seen),
                (unsigned long long)device->uptime_seconds,
                device->sequence);
        if (device->rtt_ms < 0.0) appendf(buffer, JSON_BUFFER, &used, "null");
        else appendf(buffer, JSON_BUFFER, &used, "%.2f", device->rtt_ms);
        appendf(buffer, JSON_BUFFER, &used, "}");
    }
    pthread_mutex_unlock(&state_mutex);

    appendf(buffer, JSON_BUFFER, &used, "]}");
    return buffer;
}

static char *make_summary_json(void) {
    char *buffer = calloc(1, 1024);
    if (buffer == NULL) return NULL;

    size_t total = 0, online = 0, offline = 0, measured = 0;
    double rtt_total = 0.0;

    pthread_mutex_lock(&state_mutex);
    for (size_t i = 0; i < MAX_DEVICES; ++i) {
        const Device *device = &devices[i];
        if (!device->used) continue;
        total++;
        if (device->online) {
            online++;
            if (device->rtt_ms >= 0.0) {
                rtt_total += device->rtt_ms;
                measured++;
            }
        } else {
            offline++;
        }
    }
    size_t total_events = event_count;
    pthread_mutex_unlock(&state_mutex);

    double average = measured ? rtt_total / (double)measured : -1.0;
    if (average < 0.0) {
        snprintf(buffer, 1024,
                 "{\"total_devices\":%zu,\"online_devices\":%zu,"
                 "\"offline_devices\":%zu,\"average_rtt_ms\":null,"
                 "\"events_recorded\":%zu}",
                 total, online, offline, total_events);
    } else {
        snprintf(buffer, 1024,
                 "{\"total_devices\":%zu,\"online_devices\":%zu,"
                 "\"offline_devices\":%zu,\"average_rtt_ms\":%.2f,"
                 "\"events_recorded\":%zu}",
                 total, online, offline, average, total_events);
    }
    return buffer;
}

static char *make_events_json(void) {
    char *buffer = calloc(1, JSON_BUFFER);
    if (buffer == NULL) return NULL;
    size_t used = 0;
    appendf(buffer, JSON_BUFFER, &used, "{\"events\":[");

    pthread_mutex_lock(&state_mutex);
    size_t shown = 0;
    for (size_t i = event_count; i > 0 && shown < 100; --i) {
        const Event *event = &events[i - 1];
        if (shown > 0) appendf(buffer, JSON_BUFFER, &used, ",");
        appendf(buffer, JSON_BUFFER, &used, "{\"timestamp\":%lld,\"type\":",
                (long long)event->timestamp);
        append_json_string(buffer, JSON_BUFFER, &used, event->type);
        appendf(buffer, JSON_BUFFER, &used, ",\"device_id\":");
        append_json_string(buffer, JSON_BUFFER, &used, event->device_id);
        appendf(buffer, JSON_BUFFER, &used, ",\"hostname\":");
        append_json_string(buffer, JSON_BUFFER, &used, event->hostname);
        appendf(buffer, JSON_BUFFER, &used, ",\"ip\":");
        append_json_string(buffer, JSON_BUFFER, &used, event->ip);
        appendf(buffer, JSON_BUFFER, &used, "}");
        shown++;
    }
    pthread_mutex_unlock(&state_mutex);

    appendf(buffer, JSON_BUFFER, &used, "]}");
    return buffer;
}

static void send_all(int fd, const char *data, size_t length) {
    size_t sent = 0;
    while (sent < length) {
        ssize_t result = send(fd, data + sent, length - sent, 0);
        if (result <= 0) break;
        sent += (size_t)result;
    }
}

static void send_response(int fd, int status, const char *reason,
                          const char *content_type, const char *body) {
    char header[1024];
    size_t body_length = strlen(body);
    int header_length;
    if (response_cors_origin[0] != '\0') {
        header_length = snprintf(
            header, sizeof(header),
            "HTTP/1.1 %d %s\r\n"
            "Content-Type: %s; charset=utf-8\r\n"
            "Content-Length: %zu\r\n"
            "Connection: close\r\n"
            "Cache-Control: no-store\r\n"
            "X-Content-Type-Options: nosniff\r\n"
            "Referrer-Policy: no-referrer\r\n"
            "Access-Control-Allow-Origin: %s\r\n"
            "Access-Control-Allow-Methods: GET, OPTIONS\r\n"
            "Access-Control-Allow-Headers: Accept, Content-Type\r\n"
            "Access-Control-Allow-Private-Network: true\r\n"
            "Vary: Origin\r\n\r\n",
            status, reason, content_type, body_length, response_cors_origin);
    } else {
        header_length = snprintf(
            header, sizeof(header),
            "HTTP/1.1 %d %s\r\n"
            "Content-Type: %s; charset=utf-8\r\n"
            "Content-Length: %zu\r\n"
            "Connection: close\r\n"
            "Cache-Control: no-store\r\n"
            "X-Content-Type-Options: nosniff\r\n"
            "Referrer-Policy: no-referrer\r\n\r\n",
            status, reason, content_type, body_length);
    }
    if (header_length > 0 && (size_t)header_length < sizeof(header)) {
        send_all(fd, header, (size_t)header_length);
        send_all(fd, body, body_length);
    }
}

static void serve_static_file(int fd, const char *path) {
    const char *file_path = NULL;
    const char *mime = "text/plain";

    if (strcmp(path, "/") == 0 || strcmp(path, "/index.html") == 0) {
        file_path = "web/index.html";
        mime = "text/html";
    } else if (strcmp(path, "/styles.css") == 0) {
        file_path = "web/styles.css";
        mime = "text/css";
    } else if (strcmp(path, "/app.js") == 0) {
        file_path = "web/app.js";
        mime = "application/javascript";
    }

    if (file_path == NULL) {
        send_response(fd, 404, "Not Found", "application/json",
                      "{\"error\":\"route_not_found\"}");
        return;
    }

    FILE *file = fopen(file_path, "rb");
    if (file == NULL) {
        send_response(fd, 500, "Internal Server Error", "application/json",
                      "{\"error\":\"dashboard_files_not_found\","
                      "\"hint\":\"Run the server from the repository root.\"}");
        return;
    }

    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        send_response(fd, 500, "Internal Server Error", "text/plain", "File error");
        return;
    }
    long file_size = ftell(file);
    if (file_size < 0 || file_size > 2 * 1024 * 1024 ||
        fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        send_response(fd, 500, "Internal Server Error", "text/plain", "File size error");
        return;
    }

    char *body = malloc((size_t)file_size + 1);
    if (body == NULL) {
        fclose(file);
        send_response(fd, 500, "Internal Server Error", "text/plain", "Out of memory");
        return;
    }
    size_t read_count = fread(body, 1, (size_t)file_size, file);
    fclose(file);
    body[read_count] = '\0';
    send_response(fd, 200, "OK", mime, body);
    free(body);
}

static void *http_client(void *argument) {
    int fd = *(int *)argument;
    free(argument);

    char request[HTTP_BUFFER];
    ssize_t received = recv(fd, request, sizeof(request) - 1, 0);
    if (received <= 0) {
        close(fd);
        return NULL;
    }
    request[received] = '\0';
    set_response_origin_from_request(request);

    char method[8] = {0};
    char path[256] = {0};
    if (sscanf(request, "%7s %255s", method, path) != 2) {
        send_response(fd, 400, "Bad Request", "application/json",
                      "{\"error\":\"bad_request\"}");
        close(fd);
        return NULL;
    }

    if (strcmp(method, "OPTIONS") == 0) {
        send_response(fd, 204, "No Content", "application/json", "");
    } else if (strcmp(method, "GET") != 0) {
        send_response(fd, 405, "Method Not Allowed", "application/json",
                      "{\"error\":\"method_not_allowed\"}");
    } else if (strcmp(path, "/api/health") == 0) {
        char body[256];
        snprintf(body, sizeof(body),
                 "{\"ok\":true,\"name\":\"CampusNet\",\"version\":\"0.1.0\","
                 "\"uptime_seconds\":%lld}",
                 (long long)(wall_time() - server_started_at));
        send_response(fd, 200, "OK", "application/json", body);
    } else if (strcmp(path, "/api/summary") == 0) {
        char *body = make_summary_json();
        if (body != NULL) {
            send_response(fd, 200, "OK", "application/json", body);
            free(body);
        } else {
            send_response(fd, 500, "Internal Server Error", "application/json",
                          "{\"error\":\"out_of_memory\"}");
        }
    } else if (strcmp(path, "/api/devices") == 0) {
        char *body = make_devices_json();
        if (body != NULL) {
            send_response(fd, 200, "OK", "application/json", body);
            free(body);
        } else {
            send_response(fd, 500, "Internal Server Error", "application/json",
                          "{\"error\":\"out_of_memory\"}");
        }
    } else if (strcmp(path, "/api/events") == 0) {
        char *body = make_events_json();
        if (body != NULL) {
            send_response(fd, 200, "OK", "application/json", body);
            free(body);
        } else {
            send_response(fd, 500, "Internal Server Error", "application/json",
                          "{\"error\":\"out_of_memory\"}");
        }
    } else {
        serve_static_file(fd, path);
    }

    close(fd);
    return NULL;
}

static int parse_port(const char *value, int fallback) {
    char *end = NULL;
    long port = strtol(value, &end, 10);
    if (end == value || *end != '\0' || port < 1 || port > 65535) return fallback;
    return (int)port;
}

static int make_bound_socket(int type, const char *bind_address, int port) {
    int fd = socket(AF_INET, type, 0);
    if (fd < 0) return -1;

    int reuse = 1;
    (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));

    struct sockaddr_in address;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, bind_address, &address.sin_addr) != 1) {
        close(fd);
        errno = EINVAL;
        return -1;
    }

    if (bind(fd, (struct sockaddr *)&address, sizeof(address)) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static void stop_server(int signal_number) {
    (void)signal_number;
    running = 0;
    if (udp_socket_fd >= 0) close(udp_socket_fd);
    if (http_socket_fd >= 0) close(http_socket_fd);
}

int main(int argc, char **argv) {
    const char *http_bind_address = "127.0.0.1";
    const char *udp_bind_address = "0.0.0.0";
    int http_port = DEFAULT_HTTP_PORT;
    int udp_port = DEFAULT_UDP_PORT;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--bind") == 0 && i + 1 < argc) {
            http_bind_address = argv[++i];
            udp_bind_address = http_bind_address;
        } else if (strcmp(argv[i], "--http-bind") == 0 && i + 1 < argc) {
            http_bind_address = argv[++i];
        } else if (strcmp(argv[i], "--udp-bind") == 0 && i + 1 < argc) {
            udp_bind_address = argv[++i];
        } else if (strcmp(argv[i], "--http-port") == 0 && i + 1 < argc) {
            http_port = parse_port(argv[++i], DEFAULT_HTTP_PORT);
        } else if (strcmp(argv[i], "--udp-port") == 0 && i + 1 < argc) {
            udp_port = parse_port(argv[++i], DEFAULT_UDP_PORT);
        } else if (strcmp(argv[i], "--help") == 0) {
            printf("CampusNet server options:\n"
                   "  --http-bind ADDRESS  HTTP/API bind address (default 127.0.0.1)\n"
                   "  --udp-bind ADDRESS   UDP agent bind address (default 0.0.0.0)\n"
                   "  --bind ADDRESS       Set both bind addresses (legacy option)\n"
                   "  --http-port PORT     Dashboard/API TCP port (default 8080)\n"
                   "  --udp-port PORT      Agent heartbeat UDP port (default 9000)\n");
            return 0;
        } else {
            fprintf(stderr, "Unknown or incomplete argument: %s\n", argv[i]);
            return 2;
        }
    }

    signal(SIGPIPE, SIG_IGN);
    struct sigaction action;
    memset(&action, 0, sizeof(action));
    action.sa_handler = stop_server;
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);

    server_started_at = wall_time();

    udp_socket_fd = make_bound_socket(SOCK_DGRAM, udp_bind_address, udp_port);
    if (udp_socket_fd < 0) {
        perror("Unable to bind UDP heartbeat socket");
        return 1;
    }
    struct timeval udp_timeout;
    udp_timeout.tv_sec = 1;
    udp_timeout.tv_usec = 0;
    (void)setsockopt(udp_socket_fd, SOL_SOCKET, SO_RCVTIMEO,
                     &udp_timeout, sizeof(udp_timeout));

    http_socket_fd = make_bound_socket(SOCK_STREAM, http_bind_address, http_port);
    if (http_socket_fd < 0) {
        perror("Unable to bind HTTP socket");
        close(udp_socket_fd);
        return 1;
    }
    if (listen(http_socket_fd, 64) < 0) {
        perror("listen");
        close(udp_socket_fd);
        close(http_socket_fd);
        return 1;
    }

    pthread_t udp_thread;
    pthread_t monitor_thread;
    if (pthread_create(&udp_thread, NULL, udp_receiver, NULL) != 0 ||
        pthread_create(&monitor_thread, NULL, offline_monitor, NULL) != 0) {
        fprintf(stderr, "Unable to start background threads.\n");
        running = 0;
        close(udp_socket_fd);
        close(http_socket_fd);
        return 1;
    }

    printf("CampusNet server 0.1.0\n");
    printf("Dashboard/API: http://%s:%d\n", http_bind_address, http_port);
    printf("Agent heartbeats: UDP %s:%d\n", udp_bind_address, udp_port);
    printf("Offline threshold: %d seconds\n", OFFLINE_AFTER_SECONDS);
    printf("Press Ctrl+C to stop.\n");

    while (running) {
        struct sockaddr_in client;
        socklen_t client_length = sizeof(client);
        int client_fd = accept(http_socket_fd, (struct sockaddr *)&client,
                               &client_length);
        if (client_fd < 0) {
            if (errno == EINTR) continue;
            if (!running || errno == EBADF || errno == EINVAL) break;
            perror("accept");
            continue;
        }

        int *argument = malloc(sizeof(*argument));
        if (argument == NULL) {
            close(client_fd);
            continue;
        }
        *argument = client_fd;
        pthread_t worker;
        if (pthread_create(&worker, NULL, http_client, argument) != 0) {
            free(argument);
            close(client_fd);
            continue;
        }
        pthread_detach(worker);
    }

    running = 0;
    if (udp_socket_fd >= 0) close(udp_socket_fd);
    if (http_socket_fd >= 0) close(http_socket_fd);
    pthread_join(udp_thread, NULL);
    pthread_join(monitor_thread, NULL);
    printf("\nCampusNet stopped.\n");
    return 0;
}
