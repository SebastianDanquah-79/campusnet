#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <netdb.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t running = 1;

static void stop_agent(int signal_number) {
    (void)signal_number;
    running = 0;
}

static int parse_number(const char *value, int minimum, int maximum, int fallback) {
    char *end = NULL;
    long parsed = strtol(value, &end, 10);
    if (end == value || *end != '\0' || parsed < minimum || parsed > maximum) {
        return fallback;
    }
    return (int)parsed;
}

static void clean_field(char *value) {
    for (size_t i = 0; value[i] != '\0'; ++i) {
        unsigned char c = (unsigned char)value[i];
        if (c < 0x20 || c == 0x7f || c == '\t') value[i] = '_';
    }
}

static unsigned long long system_uptime_seconds(void) {
    FILE *file = fopen("/proc/uptime", "r");
    if (file != NULL) {
        double seconds = 0.0;
        if (fscanf(file, "%lf", &seconds) == 1 && seconds >= 0.0) {
            fclose(file);
            return (unsigned long long)seconds;
        }
        fclose(file);
    }

    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) == 0) {
        return (unsigned long long)now.tv_sec;
    }
    return 0;
}

static double elapsed_milliseconds(const struct timespec *start,
                                   const struct timespec *end) {
    double seconds = (double)(end->tv_sec - start->tv_sec);
    double nanoseconds = (double)(end->tv_nsec - start->tv_nsec);
    return seconds * 1000.0 + nanoseconds / 1000000.0;
}

static void usage(const char *program) {
    printf("CampusNet agent\n"
           "Usage: %s --server HOST [options]\n\n"
           "Options:\n"
           "  -s, --server HOST   Monitoring server hostname or IPv4 address\n"
           "  -p, --port PORT     Server UDP port (default 9000)\n"
           "  -i, --interval SEC  Heartbeat interval, 2-60 seconds (default 5)\n"
           "  -n, --id ID         Unique device ID (default: hostname)\n"
           "  -h, --help          Show this help\n",
           program);
}

int main(int argc, char **argv) {
    const char *server_host = NULL;
    const char *device_id_argument = NULL;
    int port = 9000;
    int interval = 5;

    for (int i = 1; i < argc; ++i) {
        if ((strcmp(argv[i], "--server") == 0 || strcmp(argv[i], "-s") == 0) &&
            i + 1 < argc) {
            server_host = argv[++i];
        } else if ((strcmp(argv[i], "--port") == 0 || strcmp(argv[i], "-p") == 0) &&
                   i + 1 < argc) {
            port = parse_number(argv[++i], 1, 65535, 9000);
        } else if ((strcmp(argv[i], "--interval") == 0 || strcmp(argv[i], "-i") == 0) &&
                   i + 1 < argc) {
            interval = parse_number(argv[++i], 2, 60, 5);
        } else if ((strcmp(argv[i], "--id") == 0 || strcmp(argv[i], "-n") == 0) &&
                   i + 1 < argc) {
            device_id_argument = argv[++i];
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            usage(argv[0]);
            return 0;
        } else {
            fprintf(stderr, "Unknown or incomplete argument: %s\n", argv[i]);
            usage(argv[0]);
            return 2;
        }
    }

    if (server_host == NULL) {
        fprintf(stderr, "A server must be supplied with --server.\n");
        usage(argv[0]);
        return 2;
    }

    char hostname[128] = "unknown-host";
    if (gethostname(hostname, sizeof(hostname) - 1) != 0) {
        perror("gethostname");
    }
    hostname[sizeof(hostname) - 1] = '\0';
    clean_field(hostname);

    char device_id[64];
    snprintf(device_id, sizeof(device_id), "%s",
             device_id_argument != NULL ? device_id_argument : hostname);
    clean_field(device_id);
    if (device_id[0] == '\0') {
        fprintf(stderr, "Device ID cannot be empty.\n");
        return 2;
    }

    struct utsname system_info;
    char platform[64] = "unknown";
    if (uname(&system_info) == 0) {
        snprintf(platform, sizeof(platform), "%.24s-%.30s",
                 system_info.sysname, system_info.machine);
    }
    clean_field(platform);

    char port_text[8];
    snprintf(port_text, sizeof(port_text), "%d", port);

    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;

    struct addrinfo *addresses = NULL;
    int lookup = getaddrinfo(server_host, port_text, &hints, &addresses);
    if (lookup != 0) {
        fprintf(stderr, "Cannot resolve server '%s': %s\n",
                server_host, gai_strerror(lookup));
        return 1;
    }

    int socket_fd = -1;
    for (struct addrinfo *address = addresses;
         address != NULL; address = address->ai_next) {
        socket_fd = socket(address->ai_family, address->ai_socktype,
                           address->ai_protocol);
        if (socket_fd < 0) continue;
        if (connect(socket_fd, address->ai_addr, address->ai_addrlen) == 0) break;
        close(socket_fd);
        socket_fd = -1;
    }
    freeaddrinfo(addresses);

    if (socket_fd < 0) {
        perror("Unable to connect UDP socket to server");
        return 1;
    }

    struct timeval timeout;
    timeout.tv_sec = 2;
    timeout.tv_usec = 0;
    (void)setsockopt(socket_fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));

    signal(SIGINT, stop_agent);
    signal(SIGTERM, stop_agent);

    printf("CampusNet agent 0.1.0\n");
    printf("Device: %s (%s)\n", hostname, device_id);
    printf("Server: %s:%d/udp, heartbeat every %d seconds\n",
           server_host, port, interval);
    printf("Press Ctrl+C to stop.\n");

    unsigned long long sequence = 0;
    double previous_rtt_ms = -1.0;

    while (running) {
        sequence++;
        char packet[512];
        int packet_length = snprintf(
            packet, sizeof(packet),
            "CN1\t%s\t%s\t%s\t%llu\t%llu\t%.2f\n",
            device_id, hostname, platform, system_uptime_seconds(),
            sequence, previous_rtt_ms);

        struct timespec sent_at;
        struct timespec received_at;
        bool acknowledged = false;

        if (packet_length > 0 && (size_t)packet_length < sizeof(packet) &&
            clock_gettime(CLOCK_MONOTONIC, &sent_at) == 0) {
            ssize_t sent = send(socket_fd, packet, (size_t)packet_length, 0);
            if (sent == packet_length) {
                char response[128];
                ssize_t received = recv(socket_fd, response, sizeof(response) - 1, 0);
                if (received > 0 &&
                    clock_gettime(CLOCK_MONOTONIC, &received_at) == 0) {
                    response[received] = '\0';
                    char expected[64];
                    snprintf(expected, sizeof(expected), "ACK\t%llu", sequence);
                    if (strncmp(response, expected, strlen(expected)) == 0) {
                        previous_rtt_ms = elapsed_milliseconds(&sent_at, &received_at);
                        acknowledged = true;
                    }
                }
            }
        }

        if (acknowledged) {
            printf("Heartbeat #%llu acknowledged | RTT %.2f ms\n",
                   sequence, previous_rtt_ms);
        } else {
            previous_rtt_ms = -1.0;
            printf("Heartbeat #%llu sent | no acknowledgement received\n", sequence);
        }
        fflush(stdout);

        struct timespec delay;
        delay.tv_sec = interval;
        delay.tv_nsec = 0;
        while (running && nanosleep(&delay, &delay) < 0 && errno == EINTR) {
            /* Resume the remaining delay unless Ctrl+C was pressed. */
        }
    }

    close(socket_fd);
    printf("\nCampusNet agent stopped.\n");
    return 0;
}
