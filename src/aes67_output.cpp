#include "aes67_output.h"
#include "aes67_ptp.h"
#include "aes67_sdp.h"
#include "aes67_sap.h"
#include "audio_convert_vdsp.h"
#include "cfg.h"
#include "util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <errno.h>
#include <math.h>
#include <fcntl.h>
#include <pthread.h>
#include <time.h>
#include "ringbuffer.h"
#include <limits.h>
#include <math.h>

// Structure pour l'en-tête RTP
typedef struct {
    uint16_t first_word;  // Version(2) + Padding(1) + Extension(1) + CSRC_Count(4) + Marker(1) + Payload_Type(7)
    uint16_t sequence_number;
    uint32_t timestamp;
    uint32_t ssrc;
} __attribute__((packed)) rtp_header_t;

// Configuration par défaut (sécurisée pour les routeurs/box : TTL=1 local, DSCP=0 Best Effort)
static const aes67_config_t default_config = {
    .destination_ip = "239.69.145.58",
    .destination_port = 5004,
    .sample_rate = 48000,
    .channels = 2,
    .bit_depth = 24,  // 24-bit (L24) standard AES67 (attendu par le serveur Linux OBS)
    .multicast = true,
    .active = false,
    .ttl = 1,         // TTL=1 strictement limité au LAN L2 (évite l'inspection L3 par la box fibre)
    .dscp = 0,        // DSCP=0 par défaut (évite d'affamer les files VoIP/ARP/NAT de la box)
    .outgoing_if = "",
    .multicast_loopback = false,
    .packet_duration_ms = 1.0f  // 1ms par défaut pour compatibilité AES67
};

bool aes67_is_multicast_ip(const char* ip) {
    if (!ip || ip[0] == '\0') {
        return false;
    }
    struct in_addr addr;
    if (inet_pton(AF_INET, ip, &addr) != 1) {
        return false;
    }
    uint32_t host_ip = ntohl(addr.s_addr);
    return (host_ip >= 0xE0000000U && host_ip <= 0xEFFFFFFFU);
}

// Instance globale AES67
static aes67_output_t global_aes67_output = {0};

// Variables globales pour l'instance AES67
static int aes67_socket = -1;
static uint16_t aes67_sequence_number = 0;
static uint32_t aes67_timestamp = 0;

// La source (console) et ce Mac ont chacun leur horloge. Les paquets sont émis au
// rythme de la source : la cadence est ajustée pour que le creux du tampon reste à
// AES67_MARGIN_MS. Sans cela, le tampon finit toujours par se vider ou déborder.
#define AES67_MARGIN_MS 15.0
#define AES67_EXCESS_MS 100.0 // au-delà, un seul saut plutôt qu'un retard durable
#define AES67_WINDOW_S 2.0
#define AES67_MAX_PPM 500.0

// Fonction pour obtenir l'instance globale
aes67_output_t* aes67_output_get_global_instance(void) {
    return &global_aes67_output;
}

// Variables globales pour PLL et configuration optimisée
static audio_pll_t aes67_pll;
static audio_convert_config_t aes67_convert_config;

// Initialisation de la sortie AES67
static void* aes67_sender_thread(void* arg);

int aes67_output_init(aes67_output_t* output) {
    if (!output) {
        return -1;
    }

    // Sauvegarder TOUS les paramètres pré-configurés avant d'appliquer les valeurs par défaut
    aes67_config_t saved_cfg = output->config;

    // Initialiser la configuration avec les valeurs par défaut
    output->config = default_config;
    
    // Restaurer les paramètres pré-configurés s'ils sont valides
    if (saved_cfg.destination_ip[0] != '\0') {
        strncpy(output->config.destination_ip, saved_cfg.destination_ip, sizeof(output->config.destination_ip) - 1);
        output->config.destination_ip[sizeof(output->config.destination_ip) - 1] = '\0';
    }
    if (saved_cfg.destination_port > 0 && saved_cfg.destination_port <= 65535) {
        output->config.destination_port = saved_cfg.destination_port;
    }
    if (saved_cfg.sample_rate > 0) {
        output->config.sample_rate = saved_cfg.sample_rate;
    }
    if (saved_cfg.channels > 0) {
        output->config.channels = saved_cfg.channels;
    }
    if (saved_cfg.bit_depth == 16 || saved_cfg.bit_depth == 24) {
        output->config.bit_depth = saved_cfg.bit_depth;
    }
    if (saved_cfg.packet_duration_ms >= 0.125f && saved_cfg.packet_duration_ms <= 4.0f) {
        output->config.packet_duration_ms = saved_cfg.packet_duration_ms;
    }
    strncpy(output->config.outgoing_if, saved_cfg.outgoing_if, sizeof(output->config.outgoing_if) - 1);
    output->config.outgoing_if[sizeof(output->config.outgoing_if) - 1] = '\0';
    output->config.multicast_loopback = saved_cfg.multicast_loopback;
    output->config.ttl = (saved_cfg.ttl >= 1 && saved_cfg.ttl <= 255) ? saved_cfg.ttl : default_config.ttl;
    output->config.dscp = (saved_cfg.dscp >= 0 && saved_cfg.dscp <= 63) ? saved_cfg.dscp : default_config.dscp;
    output->config.multicast = aes67_is_multicast_ip(output->config.destination_ip);
    
    printf("[DEBUG]  AES67 INIT: dest=%s:%d (%s), sr=%d, bits=%d, ttl=%d, dscp=%d, if='%s', loop=%d\n", 
           output->config.destination_ip, output->config.destination_port,
           output->config.multicast ? "MULTICAST" : "UNICAST",
           output->config.sample_rate, output->config.bit_depth,
           output->config.ttl, output->config.dscp,
           output->config.outgoing_if, output->config.multicast_loopback);
    
    output->instance = NULL;
    output->output_buffer = NULL;
    output->buffer_size = 0;
    output->initialized = false;

    // Initialiser le module de conversion audio optimisée
    if (audio_convert_init() != 0) {
        fprintf(stderr, "AES67: Erreur lors de l'initialisation du module audio\n");
        return -1;
    }

    // Configuration des conversions optimisées selon cfg
    aes67_convert_config.use_vdsp = cfg.audio_perf.use_vdsp;
    aes67_convert_config.dither_type = (dither_type_t)cfg.audio_perf.dither_type;
    aes67_convert_config.clip_protection = cfg.audio_perf.clip_protection;
    aes67_convert_config.noise_floor_db = -144.0f;

    // Initialiser le mini-PLL si activé
    if (cfg.audio_perf.pll_enabled) {
        if (audio_pll_init(&aes67_pll, (double)output->config.sample_rate, 
                          (double)cfg.audio_perf.pll_window_s) != 0) {
            fprintf(stderr, "AES67: Erreur lors de l'initialisation PLL\n");
            return -1;
        }
        printf("AES67: Mini-PLL initialisé pour stabilisation à %.0f Hz\n", 
               (double)output->config.sample_rate);
    }

    // Initialiser PTP, SDP et SAP
    if (ptp_init(&output->ptp_state) != 0) {
        fprintf(stderr, "AES67: Erreur lors de l'initialisation PTP\n");
        return -1;
    }
    
    if (sdp_init(&output->sdp_state) != 0) {
        fprintf(stderr, "AES67: Erreur lors de l'initialisation SDP\n");
        ptp_cleanup(&output->ptp_state);
        return -1;
    }
    
    if (sap_init(&output->sap_state) != 0) {
        fprintf(stderr, "AES67: Erreur lors de l'initialisation SAP\n");
        ptp_cleanup(&output->ptp_state);
        sdp_cleanup(&output->sdp_state);
        return -1;
    }
    strncpy(output->sap_state.config.outgoing_if, output->config.outgoing_if,
            sizeof(output->sap_state.config.outgoing_if) - 1);
    output->sap_state.config.outgoing_if[sizeof(output->sap_state.config.outgoing_if) - 1] = '\0';
    output->sap_state.config.sap_ttl = (uint8_t)output->config.ttl;

    // Créer un socket UDP
    aes67_socket = socket(AF_INET, SOCK_DGRAM, 0);
    if (aes67_socket < 0) {
        fprintf(stderr, "AES67: Erreur lors de la création du socket\n");
        return -1;
    }

    // Options socket selon config
    int ttl = output->config.ttl;
    setsockopt(aes67_socket, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));
    int loop = output->config.multicast_loopback ? 1 : 0;
    int ret_loop = setsockopt(aes67_socket, IPPROTO_IP, IP_MULTICAST_LOOP, &loop, sizeof(loop));
    printf("[CONFIG]  AES67: Multicast loopback = %d, setsockopt result = %d (errno=%d)\n", 
           loop, ret_loop, errno);
    int tos = (output->config.dscp & 0x3F) << 2; // DSCP to TOS
    setsockopt(aes67_socket, IPPROTO_IP, IP_TOS, &tos, sizeof(tos));
    if (output->config.outgoing_if[0] != '\0') {
        struct in_addr ifaddr;
        ifaddr.s_addr = inet_addr(output->config.outgoing_if);
        if (ifaddr.s_addr != INADDR_NONE) {
            int ret = setsockopt(aes67_socket, IPPROTO_IP, IP_MULTICAST_IF, &ifaddr, sizeof(ifaddr));
            if (ret == 0) {
                printf("[OK]  AES67: Interface multicast configurée: %s\n", output->config.outgoing_if);
            } else {
                fprintf(stderr, "[ERROR]  AES67: Erreur setsockopt IP_MULTICAST_IF: %s (errno=%d)\n", 
                        strerror(errno), errno);
            }
        } else {
            fprintf(stderr, "[ERROR]  AES67: Adresse interface invalide: %s\n", output->config.outgoing_if);
        }
    } else {
        printf("[WARN]   AES67: Aucune interface configurée - utilisation interface par défaut\n");
    }
    // Non-bloquant et timeout d'envoi pour éviter blocages à la fermeture
    int flags_nb = fcntl(aes67_socket, F_GETFL, 0);
    fcntl(aes67_socket, F_SETFL, flags_nb | O_NONBLOCK);
    struct timeval snd_timeout; snd_timeout.tv_sec = 0; snd_timeout.tv_usec = 50000; // 50 ms
    setsockopt(aes67_socket, SOL_SOCKET, SO_SNDTIMEO, &snd_timeout, sizeof(snd_timeout));

    // Configurer l'adresse de destination
    struct sockaddr_in dest_addr;
    memset(&dest_addr, 0, sizeof(dest_addr));
    dest_addr.sin_family = AF_INET;
    dest_addr.sin_port = htons(output->config.destination_port);
    dest_addr.sin_addr.s_addr = inet_addr(output->config.destination_ip);

    // Allouer un buffer pour les données audio converties (durée configurable)
    size_t samples_per_buffer = (size_t)(output->config.sample_rate * output->config.packet_duration_ms / 1000.0f);
    if (output->config.bit_depth == 16) {
        output->buffer_size = samples_per_buffer * output->config.channels * 2; // 2 bytes par sample
    } else {
        output->buffer_size = samples_per_buffer * output->config.channels * 3; // 3 bytes par sample
    }
    output->output_buffer = malloc(output->buffer_size);
    if (!output->output_buffer) {
        fprintf(stderr, "AES67: Erreur lors de l'allocation du buffer\n");
        close(aes67_socket);
        return -1;
    }

    // Buffer paquet (RTP header + payload 1ms) réutilisable
    output->packet_buffer_size = sizeof(rtp_header_t) + output->buffer_size;
    output->packet_buffer = malloc(output->packet_buffer_size);
    if (!output->packet_buffer) {
        fprintf(stderr, "AES67: Erreur lors de l'allocation du buffer paquet\n");
        free(output->output_buffer);
        output->output_buffer = NULL;
        close(aes67_socket);
        return -1;
    }

    // Init ringbuffer et thread d'envoi
    output->samples_per_packet = samples_per_buffer; // Durée configurable par canal
    output->float_packet_buffer_size = samples_per_buffer * output->config.channels * sizeof(float);
    output->float_packet_buffer = malloc(output->float_packet_buffer_size);
    if (!output->float_packet_buffer) {
        fprintf(stderr, "AES67: Erreur alloc buffer float\n");
        free(output->packet_buffer);
        free(output->output_buffer);
        close(aes67_socket);
        return -1;
    }
    // Ringbuffer doit pouvoir contenir au moins 200ms pour absorber les gros buffers du mixer
    // Le mixer peut envoyer jusqu'à ~100ms d'un coup (19200 bytes pour 48kHz stéréo)
    size_t rb_packets = 256; // ~256ms
    if (cfg.audio.buffer_ms > 0) {
        size_t needed = (size_t)((4.0 * cfg.audio.buffer_ms + AES67_EXCESS_MS) / output->config.packet_duration_ms);
        if (needed > rb_packets) rb_packets = needed;
    }
    output->input_rb_capacity = output->float_packet_buffer_size * rb_packets;
    output->last_write_bytes = 0;
    output->clock_ppm = 0;
    output->buffer_min_ms = 0;
    ringbuf_t* rb = (ringbuf_t*)malloc(sizeof(ringbuf_t));
    if (!rb) {
        fprintf(stderr, "AES67: Erreur alloc ringbuffer struct\n");
        free(output->float_packet_buffer);
        free(output->packet_buffer);
        free(output->output_buffer);
        close(aes67_socket);
        return -1;
    }
    rb_init(rb, (unsigned int)output->input_rb_capacity);
    output->input_rb_handle = rb;

    output->sender_running = true;
    pthread_t* th = (pthread_t*)malloc(sizeof(pthread_t));
    output->sender_thread_handle = th;
    if (pthread_create(th, NULL, aes67_sender_thread, output) != 0) {
        fprintf(stderr, "AES67: Erreur création thread envoi\n");
        output->sender_running = false;
        if (rb) { rb_free(rb); free(rb); }
        free(output->float_packet_buffer);
        free(output->packet_buffer);
        free(output->output_buffer);
        close(aes67_socket);
        return -1;
    }

    output->initialized = true;
    printf("AES67: Sortie initialisée - %s:%d, %dHz, %d canaux, %d bits, %.3fms paquets\n",
           output->config.destination_ip, output->config.destination_port,
           output->config.sample_rate, output->config.channels, output->config.bit_depth,
           output->config.packet_duration_ms);
    
    // 🔍 DIAGNOSTIC: Afficher les détails de configuration
    uint8_t payload_type = (output->config.bit_depth == 16) ? 10 : 96;
    const char* format_name = (output->config.bit_depth == 16) ? "PCM16" : "L24";
    printf("[DEBUG]  AES67 CONFIG: Format=%s, PayloadType=%d, Compatibilité=%s\n", 
           format_name, payload_type, 
           (payload_type == 10) ? "ÉLEVÉE (PCM16)" : "LIMITÉE (L24)");

    return 0;
}

// Envoi de données audio via AES67
int aes67_output_send(aes67_output_t* output, const void* audio_data, size_t data_size) {
    if (!output || !output->initialized || !audio_data || data_size == 0) {
        return -1;
    }

    if (!output->config.active) {
        return 0; // Sortie désactivée, pas d'erreur
    }

    // Écrire les données float interleavées dans le ringbuffer
    ringbuf_t* rb = (ringbuf_t*)output->input_rb_handle;
    if (rb) {
        output->last_write_bytes = data_size;
        // rb_write() ne vérifie pas la place : un débordement corromprait le tampon
        if (data_size + (size_t)rb_filled(rb) > output->input_rb_capacity) {
            output->rb_drops++;
        } else {
            rb_write(rb, (char*)audio_data, (unsigned int)data_size);
        }
    }

    return 0;
}

// Jeter le son le plus ancien
static void aes67_discard(aes67_output_t* output, ringbuf_t* rb, size_t bytes) {
    while (bytes > 0) {
        size_t n = bytes < output->float_packet_buffer_size ? bytes : output->float_packet_buffer_size;
        rb_read_len(rb, (char*)output->float_packet_buffer, (unsigned int)n);
        bytes -= n;
    }
}

// Thread d'envoi AES67 (émission RTP isochrone continue avec limiteur anti-rafale)
static void* aes67_sender_thread(void* arg) {
    aes67_output_t* output = (aes67_output_t*)arg;
    size_t float_block_bytes = output->samples_per_packet * output->config.channels * sizeof(float);
    size_t samples_block_total = output->samples_per_packet * output->config.channels;

    struct sockaddr_in dest_addr;
    memset(&dest_addr, 0, sizeof(dest_addr));
    dest_addr.sin_family = AF_INET;
    dest_addr.sin_port = htons(output->config.destination_port);
    dest_addr.sin_addr.s_addr = inet_addr(output->config.destination_ip);

    char current_ip[16] = {0};
    int current_port = output->config.destination_port;
    strncpy(current_ip, output->config.destination_ip, sizeof(current_ip) - 1);

    // Durée réelle du paquet (à 44,1 kHz : 44 échantillons, soit un peu moins de 1 ms)
    double nominal_ns = 1e9 * (double)output->samples_per_packet / (double)output->config.sample_rate;
    uint64_t packet_duration_ns = (uint64_t)nominal_ns;
    if (packet_duration_ns == 0) packet_duration_ns = 1000000ULL;

    // Espacement minimal incompressible entre deux paquets (50% de la période nominale, ex: 500 µs)
    // Empêche toute rafale (micro-burst) à vitesse filaire susceptible de bloquer une box ou un switch.
    uint64_t min_inter_packet_ns = packet_duration_ns / 2;
    if (min_inter_packet_ns < 250000ULL) min_inter_packet_ns = 250000ULL;

    uint64_t target_time_ns = audio_get_monotonic_time_ns();
    uint64_t last_send_ns = 0;
    uint64_t rate_window_start_ns = target_time_ns;
    unsigned long long rate_window_pkts = 0;
    unsigned long long rate_window_bytes = 0;
    double nominal_interval_us = (double)packet_duration_ns / 1000.0;

    // Asservissement de la cadence sur la source
    const double frame_bytes = (double)output->config.channels * sizeof(float);
    const double bytes_per_ms = frame_bytes * output->config.sample_rate / 1000.0;
    const size_t margin_bytes = (size_t)(AES67_MARGIN_MS * output->config.sample_rate / 1000.0) * (size_t)frame_bytes;
    bool primed = false;      // le tampon a atteint sa marge de départ
    bool starved = false;     // un trou est en cours
    double drift_ppm = 0.0;   // écart d'horloge appris
    double pace_ppm = 0.0;    // correction appliquée (positive : émettre plus vite)
    double target_frac_ns = 0.0;
    int window_min = INT_MAX;
    uint64_t window_start_ns = target_time_ns;

    while (output->sender_running) {
        if (!output->config.active) {
            output->current_pps = 0.0;
            output->current_kbps = 0.0;
            usleep(10000); // 10ms d'attente quand inactif
            target_time_ns = audio_get_monotonic_time_ns(); // Reset target_time à la reprise
            rate_window_start_ns = target_time_ns;
            rate_window_pkts = 0;
            rate_window_bytes = 0;
            last_send_ns = 0;
            primed = false;
            continue;
        }

        // Prise en compte dynamique d'un changement d'adresse IP ou de port (Unicast <-> Multicast)
        if (output->config.destination_port != current_port ||
            strncmp(output->config.destination_ip, current_ip, sizeof(current_ip) - 1) != 0) {
            strncpy(current_ip, output->config.destination_ip, sizeof(current_ip) - 1);
            current_ip[sizeof(current_ip) - 1] = '\0';
            current_port = output->config.destination_port;
            dest_addr.sin_port = htons(current_port);
            dest_addr.sin_addr.s_addr = inet_addr(current_ip);
            printf("[CONFIG]  AES67 SENDER: Cible RTP mise à jour dynamiquement -> %s:%d (%s)\n",
                   current_ip, current_port,
                   aes67_is_multicast_ip(current_ip) ? "MULTICAST" : "UNICAST");
        }

        // Garantie anti-rafale : imposer un intervalle minimum depuis le dernier sendto()
        if (last_send_ns > 0) {
            uint64_t pre_now_ns = audio_get_monotonic_time_ns();
            if (pre_now_ns < last_send_ns + min_inter_packet_ns) {
                uint64_t guard_ns = (last_send_ns + min_inter_packet_ns) - pre_now_ns;
                struct timespec gts;
                gts.tv_sec = (time_t)(guard_ns / 1000000000ULL);
                gts.tv_nsec = (long)(guard_ns % 1000000000ULL);
                nanosleep(&gts, NULL);
            }
        }

        ringbuf_t* rb = (ringbuf_t*)output->input_rb_handle;
        int filled = rb ? rb_filled(rb) : 0;

        if (!primed) {
            // Attendre un bloc du mixer plus la marge, puis repartir exactement de là
            size_t wanted = output->last_write_bytes + margin_bytes;
            if (output->last_write_bytes > 0 && filled >= (int)wanted) {
                aes67_discard(output, rb, (size_t)filled - wanted);
                filled = (int)wanted;
                primed = true;
                starved = false;
                window_min = INT_MAX;
                window_start_ns = audio_get_monotonic_time_ns();
            }
        } else if (filled < window_min) {
            window_min = filled;
        }

        if (!primed) {
            memset(output->float_packet_buffer, 0, float_block_bytes);
        } else if (filled >= (int)float_block_bytes) {
            starved = false;
            // Lecture nominale d'un bloc complet depuis le ringbuffer
            rb_read_len(rb, (char*)output->float_packet_buffer, (unsigned int)float_block_bytes);
        } else if (filled > 0) {
            // Données partielles : lecture puis complétion par du silence
            rb_read_len(rb, (char*)output->float_packet_buffer, (unsigned int)filled);
            memset((char*)output->float_packet_buffer + filled, 0, float_block_bytes - (size_t)filled);
            if (!starved) output->rb_underruns++;
            starved = true;
        } else {
            // Silence complet (absence de données ou blanc antenne) : émission de zéros
            memset(output->float_packet_buffer, 0, float_block_bytes);
            if (!starved) output->rb_underruns++; // un trou, quelle que soit sa durée
            starved = true;
        }

        uint64_t window_now_ns = audio_get_monotonic_time_ns();
        if (primed && window_now_ns > window_start_ns + (uint64_t)(AES67_WINDOW_S * 1e9) && window_min != INT_MAX) {
            double min_ms = window_min / bytes_per_ms;
            if (min_ms > AES67_MARGIN_MS + AES67_EXCESS_MS) {
                aes67_discard(output, rb, (size_t)window_min - margin_bytes);
                output->rb_drops++;
                min_ms = AES67_MARGIN_MS;
            }
            double error_ms = min_ms - AES67_MARGIN_MS;
            drift_ppm += 0.9 * AES67_WINDOW_S * error_ms;
            drift_ppm = fmax(-AES67_MAX_PPM, fmin(AES67_MAX_PPM, drift_ppm));
            pace_ppm = fmax(-AES67_MAX_PPM, fmin(AES67_MAX_PPM, drift_ppm + 60.0 * error_ms));
            output->clock_ppm = drift_ppm;
            output->buffer_min_ms = min_ms;
            window_min = INT_MAX;
            window_start_ns = window_now_ns;
        }

        // Mise à jour du mini-PLL si activé
        if (cfg.audio_perf.pll_enabled) {
            uint64_t timestamp_ns = audio_get_monotonic_time_ns();
            audio_pll_update(&aes67_pll, timestamp_ns, output->samples_per_packet);
        }

        // Conversion optimisée avec vDSP (Float -> PCM16 ou L24)
        if (output->config.bit_depth == 16) {
            audio_convert_float_to_pcm16_vdsp((const float*)output->float_packet_buffer, 
                                             (int16_t*)output->output_buffer, 
                                             samples_block_total, &aes67_convert_config);
        } else {
            audio_convert_float_to_l24_vdsp((const float*)output->float_packet_buffer, 
                                           (uint8_t*)output->output_buffer, 
                                           samples_block_total, &aes67_convert_config);
        }

        // Construction de l'en-tête RTP standard (RFC 3550)
        rtp_header_t* hdr = (rtp_header_t*)output->packet_buffer;
        memset(hdr, 0, sizeof(*hdr));
        uint8_t payload_type = (output->config.bit_depth == 16) ? 10 : 96;
        hdr->first_word = htons((2 << 14) | (payload_type << 0));
        hdr->sequence_number = htons(aes67_sequence_number++);
        hdr->timestamp = htonl(aes67_timestamp);
        hdr->ssrc = htonl(0x12345678);

        size_t payload_bytes = (output->config.bit_depth == 16)
                                 ? samples_block_total * 2
                                 : samples_block_total * 3;
        void* payload_ptr = (uint8_t*)output->packet_buffer + sizeof(rtp_header_t);
        memcpy(payload_ptr, output->output_buffer, payload_bytes);

        size_t packet_size = sizeof(rtp_header_t) + payload_bytes;
        ssize_t sent = sendto(aes67_socket, output->packet_buffer, packet_size, 0,
                              (struct sockaddr*)&dest_addr, sizeof(dest_addr));

        int send_errno = errno;
        uint64_t now_ns = audio_get_monotonic_time_ns();
        if (sent >= 0) {
            output->packets_sent++;
            output->bytes_sent += (unsigned long long)sent;
            rate_window_pkts++;
            rate_window_bytes += (unsigned long long)sent;
            if (last_send_ns > 0) {
                double interval_us = (double)(now_ns - last_send_ns) / 1000.0;
                output->last_interval_us = interval_us;
                double diff_us = fabs(interval_us - nominal_interval_us);
                output->jitter_us += (diff_us - output->jitter_us) / 16.0;
            }
        } else {
            output->send_errors++;
            output->last_errno = send_errno;
            output->last_send_error_s = (double)now_ns / 1e9;
        }

        // Calcul du débit effectif (pps & kbps) sur fenêtre glissante de 500 ms
        if (now_ns > rate_window_start_ns + 500000000ULL) {
            double dt_s = (double)(now_ns - rate_window_start_ns) / 1000000000.0;
            if (dt_s > 0.0) {
                output->current_pps = (double)rate_window_pkts / dt_s;
                output->current_kbps = ((double)rate_window_bytes * 8.0) / 1000.0 / dt_s;
            }
            rate_window_start_ns = now_ns;
            rate_window_pkts = 0;
            rate_window_bytes = 0;
        }
        last_send_ns = now_ns;

        // Le timestamp RTP progresse de manière continue et linéaire
        aes67_timestamp += (uint32_t)output->samples_per_packet;

        // Pacing régulier haute précision (1ms) sans rafale de rattrapage
        target_frac_ns += nominal_ns * (1.0 - pace_ppm * 1e-6);
        target_time_ns += (uint64_t)target_frac_ns;
        target_frac_ns -= (double)(uint64_t)target_frac_ns;

        if (target_time_ns > now_ns) {
            uint64_t sleep_ns = target_time_ns - now_ns;
            struct timespec ts;
            ts.tv_sec = (time_t)(sleep_ns / 1000000000ULL);
            ts.tv_nsec = (long)(sleep_ns % 1000000000ULL);
            nanosleep(&ts, &ts);
        } else if (now_ns > target_time_ns + 100000000ULL) {
            // Un petit retard se rattrape, sinon la cadence moyenne baisse et le tampon gonfle.
            // min_inter_packet_ns interdit toute rafale. Au-delà de 100 ms, on repart de maintenant.
            target_time_ns = now_ns;
        }
    }

    output->sender_running = false;
    return NULL;
}

// Nettoyage de la sortie AES67
void aes67_output_cleanup(aes67_output_t* output) {
    if (!output) {
        printf("AES67: Cleanup - output NULL\n");
        return;
    }

    printf("AES67: Début cleanup...\n");

    // Désactiver d'abord pour éviter les accès concurrents
    output->config.active = false;

    // Forcer l'arrêt du thread s'il existe
    output->sender_running = false;
    
    // Attendre que les threads se terminent avec timeout
    const int max_wait_ms = 2000; // 2 secondes max
    const int check_interval_ms = 50; // Vérifier toutes les 50ms
    int waited_ms = 0;
    
    while (output->sender_running && waited_ms < max_wait_ms) {
        usleep(check_interval_ms * 1000);
        waited_ms += check_interval_ms;
    }
    
    if (output->sender_running) {
        printf("AES67: Avertissement - Thread envoi n'a pas terminé dans les temps\n");
    }
    
    if (aes67_socket >= 0) {
        // Fermer le socket de manière non-bloquante
        int flags = fcntl(aes67_socket, F_GETFL, 0);
        fcntl(aes67_socket, F_SETFL, flags | O_NONBLOCK);
        close(aes67_socket);
        aes67_socket = -1;
        printf("AES67: Socket fermée\n");
    }

    if (output->sender_thread_handle) {
        output->sender_running = false;
        pthread_t* th = (pthread_t*)output->sender_thread_handle;

        // Sur macOS, pthread_join est bloquant sans option de timeout.
        // On utilise une approche non-bloquante avec un flag volatile.
        const int max_wait_ms = 500;  // Réduit à 500ms
        const int check_interval_ms = 10;  // Vérifier toutes les 10ms
        int waited_ms = 0;
        
        // Attendre que le thread signale sa terminaison via sender_running
        while (output->sender_running && waited_ms < max_wait_ms) {
            usleep(check_interval_ms * 1000);
            waited_ms += check_interval_ms;
        }
        
        if (!output->sender_running) {
            // Le thread a signalé qu'il se termine, attendre proprement
            int join_result = pthread_join(*th, NULL);
            if (join_result == 0) {
                printf("AES67: Thread envoi arrêté proprement\n");
            } else {
                printf("AES67: Erreur pthread_join: %d (%s)\n", join_result, strerror(join_result));
            }
        } else {
            printf("AES67: Warning - Thread n'a pas répondu dans les %dms, détachement forcé\n", max_wait_ms);
            // Détacher le thread pour éviter un blocage lors de la fermeture
            pthread_detach(*th);
        }

        free(th);
        output->sender_thread_handle = NULL;
    }

    if (output->input_rb_handle) {
        ringbuf_t* rb = (ringbuf_t*)output->input_rb_handle;
        if (rb) {
            rb_free(rb);
            free(rb);
        }
        output->input_rb_handle = NULL;
    }

    // Libération sécurisée des buffers avec vérification
    if (output->output_buffer) {
        size_t buffer_size = output->buffer_size;
        free(output->output_buffer);
        output->output_buffer = NULL;
        output->buffer_size = 0;
        printf("AES67: Buffer libéré (%zu bytes)\n", buffer_size);
    }
    if (output->packet_buffer) {
        size_t packet_size = output->packet_buffer_size;
        free(output->packet_buffer);
        output->packet_buffer = NULL;
        output->packet_buffer_size = 0;
        printf("AES67: Buffer paquet libéré (%zu bytes)\n", packet_size);
    }
    if (output->float_packet_buffer) {
        size_t float_size = output->float_packet_buffer_size;
        free(output->float_packet_buffer);
        output->float_packet_buffer = NULL;
        output->float_packet_buffer_size = 0;
        printf("AES67: Buffer float libéré (%zu bytes)\n", float_size);
    }

    // Nettoyer PTP, SDP et SAP avec timeout
    printf("AES67: Cleanup PTP/SDP/SAP...\n");
    ptp_cleanup(&output->ptp_state);
    sdp_cleanup(&output->sdp_state);
    sap_cleanup(&output->sap_state);

    // Nettoyer le module audio
    audio_convert_cleanup();

    output->initialized = false;
    printf("AES67: Sortie nettoyée\n");
}

// Vérifier si la sortie AES67 est active
bool aes67_output_is_active(const aes67_output_t* output) {
    return output && output->initialized && output->config.active;
}

// Configuration de la destination (supporte Unicast et Multicast dynamiquement)
int aes67_output_set_destination(aes67_output_t* output, const char* ip, int port) {
    if (!output || !ip) {
        return -1;
    }

    strncpy(output->config.destination_ip, ip, sizeof(output->config.destination_ip) - 1);
    output->config.destination_ip[sizeof(output->config.destination_ip) - 1] = '\0';
    output->config.destination_port = port;
    output->config.multicast = aes67_is_multicast_ip(output->config.destination_ip);

    if (output->initialized) {
        aes67_output_generate_sdp(output);
        if (!output->config.multicast && !cfg.aes67.sap) {
            aes67_output_stop_sap_announcements(output);
        }
    }

    printf("AES67: Destination configurée - %s:%d (%s)\n",
           ip, port, output->config.multicast ? "MULTICAST" : "UNICAST");
    return 0;
}

// Configuration du multicast
int aes67_output_set_multicast(aes67_output_t* output, bool enable) {
    if (!output) {
        return -1;
    }

    output->config.multicast = enable;
    printf("AES67: Multicast %s\n", enable ? "activé" : "désactivé");
    return 0;
}

// Configuration du format audio
int aes67_output_set_audio_format(aes67_output_t* output, int sample_rate, int channels, int bit_depth) {
    if (!output) {
        return -1;
    }

    output->config.sample_rate = sample_rate;
    output->config.channels = channels;
    output->config.bit_depth = bit_depth;

    // Recalculer la taille du buffer si nécessaire
    if (output->output_buffer) {
        free(output->output_buffer);
        size_t samples_per_buffer = output->config.sample_rate / 1000; // 1ms de buffer
        if (output->config.bit_depth == 16) {
            output->buffer_size = samples_per_buffer * output->config.channels * 2; // 2 bytes par sample
        } else {
            output->buffer_size = samples_per_buffer * output->config.channels * 3; // 3 bytes par sample
        }
        output->output_buffer = malloc(output->buffer_size);
        if (!output->output_buffer) {
            fprintf(stderr, "AES67: Erreur lors de la réallocation du buffer\n");
            return -1;
        }
        // Recalcule du buffer paquet
        if (output->packet_buffer) {
            free(output->packet_buffer);
        }
        output->packet_buffer_size = sizeof(rtp_header_t) + output->buffer_size;
        output->packet_buffer = malloc(output->packet_buffer_size);
        if (!output->packet_buffer) {
            fprintf(stderr, "AES67: Erreur lors de l'allocation du buffer paquet\n");
            free(output->output_buffer);
            output->output_buffer = NULL;
            return -1;
        }
    }

    printf("AES67: Format audio configuré - %dHz, %d canaux, %d bits\n", sample_rate, channels, bit_depth);
    return 0;
}

// Activer/désactiver PTP
int aes67_output_enable_ptp(aes67_output_t* output, bool enable) {
    if (!output || !output->initialized) {
        return -1;
    }

    if (enable) {
        if (ptp_start_sync(&output->ptp_state) == 0) {
            printf("AES67: PTP activé et synchronisation démarrée\n");
        } else {
            printf("AES67: Erreur lors de l'activation PTP\n");
            return -1;
        }
    } else {
        ptp_stop_sync(&output->ptp_state);
        printf("AES67: PTP désactivé\n");
    }

    return 0;
}

// Générer la description SDP
int aes67_output_generate_sdp(aes67_output_t* output) {
    if (!output || !output->initialized) {
        return -1;
    }

    if (sdp_generate_session_description(&output->sdp_state, 
                                       output->config.destination_ip,
                                       output->config.destination_port,
                                       output->config.sample_rate,
                                       output->config.channels,
                                       output->config.bit_depth) == 0) {
        printf("AES67: Description SDP générée\n");
        return 0;
    } else {
        printf("AES67: Erreur lors de la génération SDP\n");
        return -1;
    }
}

// Obtenir la description SDP
const char* aes67_output_get_sdp(aes67_output_t* output) {
    if (!output || !output->initialized) {
        return NULL;
    }
    return sdp_get_session_description(&output->sdp_state);
}

// Obtenir le statut sous forme de chaîne
const char* aes67_output_get_status_string(const aes67_output_t* output) {
    if (!output) {
        return "Non initialisé";
    }

    if (!output->initialized) {
        return "Non initialisé";
    }

    if (!output->config.active) {
        return "Inactif";
    }

    return "Actif";
}

// Obtenir la latence en millisecondes
int aes67_output_get_latency_ms(const aes67_output_t* output) {
    if (!output || !output->initialized) {
        return -1;
    }

    // Latence estimée basée sur la taille du buffer (10ms par défaut)
    return 10;
}

// Démarrer les annonces SAP (uniquement pertinent en mode Multicast)
int aes67_output_start_sap_announcements(aes67_output_t* output) {
    if (!output || !output->initialized) {
        return -1;
    }

    if (!output->config.multicast) {
        printf("AES67: Mode Unicast détecté (%s) - annonces multicast SAP désactivées\n",
               output->config.destination_ip);
        return 0;
    }
    
    // Générer le SDP si pas encore fait
    if (aes67_output_generate_sdp(output) != 0) {
        return -1;
    }
    
    // Définir le contenu SDP dans SAP
    const char* sdp_content = aes67_output_get_sdp(output);
    if (!sdp_content) {
        return -1;
    }
    
    if (sap_set_sdp_content(&output->sap_state, sdp_content) != 0) {
        return -1;
    }
    
    // Démarrer les annonces
    if (sap_start_announcements(&output->sap_state) == 0) {
        printf("AES67: Annonces SAP démarrées\n");
        return 0;
    } else {
        printf("AES67: Erreur lors du démarrage des annonces SAP\n");
        return -1;
    }
}

// Arrêter les annonces SAP
int aes67_output_stop_sap_announcements(aes67_output_t* output) {
    if (!output || !output->initialized) {
        return -1;
    }
    
    if (sap_stop_announcements(&output->sap_state) == 0) {
        printf("AES67: Annonces SAP arrêtées\n");
        return 0;
    } else {
        printf("AES67: Erreur lors de l'arrêt des annonces SAP\n");
        return -1;
    }
}

// ============================================================================
// Nouvelles fonctions de contrôle pour l'interface utilisateur
// ============================================================================

// Activer la sortie AES67
int aes67_output_enable(aes67_output_t* output) {
    if (!output) {
        return -1;
    }
    
    if (!output->initialized) {
        // Initialiser si pas encore fait
        if (aes67_output_init(output) != 0) {
            return -1;
        }
    }
    
    output->config.active = true;
    
    // Générer la description SDP à jour (Unicast ou Multicast)
    aes67_output_generate_sdp(output);

    // Démarrer les annonces SAP uniquement si explicitement activé dans la config
    if (cfg.aes67.sap && output->config.multicast) {
        aes67_output_start_sap_announcements(output);
        printf("AES67: Sortie activée (Multicast + annonces SAP)\n");
    } else {
        printf("AES67: Sortie activée (%s vers %s:%d, sans SAP)\n",
               output->config.multicast ? "Multicast" : "Unicast",
               output->config.destination_ip, output->config.destination_port);
    }
    
    return 0;
}

// Désactiver la sortie AES67
int aes67_output_disable(aes67_output_t* output) {
    if (!output) {
        return -1;
    }
    
    output->config.active = false;
    
    // Arrêter les annonces SAP quand AES67 est désactivé
    aes67_output_stop_sap_announcements(output);
    
    printf("AES67: Sortie désactivée avec arrêt des annonces SAP\n");
    return 0;
}

// Configurer PTP (alias pour aes67_output_enable_ptp)
int aes67_output_set_ptp_enabled(aes67_output_t* output, bool enable) {
    return aes67_output_enable_ptp(output, enable);
}

// Configurer SAP
int aes67_output_set_sap_enabled(aes67_output_t* output, bool enable) {
    if (!output) {
        return -1;
    }
    
    if (enable) {
        return aes67_output_start_sap_announcements(output);
    } else {
        return aes67_output_stop_sap_announcements(output);
    }
}

int aes67_output_set_ttl(aes67_output_t* output, int ttl) {
    if (!output) return -1;
    output->config.ttl = (ttl >= 1 && ttl <= 255) ? ttl : 1;
    output->sap_state.config.sap_ttl = (uint8_t)output->config.ttl;
    if (aes67_socket >= 0) {
        setsockopt(aes67_socket, IPPROTO_IP, IP_MULTICAST_TTL, &output->config.ttl, sizeof(output->config.ttl));
    }
    return 0;
}

int aes67_output_set_dscp(aes67_output_t* output, int dscp) {
    if (!output) return -1;
    output->config.dscp = (dscp >= 0 && dscp <= 63) ? dscp : 0;
    int tos = (output->config.dscp & 0x3F) << 2;
    if (aes67_socket >= 0) {
        setsockopt(aes67_socket, IPPROTO_IP, IP_TOS, &tos, sizeof(tos));
    }
    return 0;
}

int aes67_output_set_interface(aes67_output_t* output, const char* if_addr) {
    if (!output || !if_addr) return -1;
    strncpy(output->config.outgoing_if, if_addr, sizeof(output->config.outgoing_if) - 1);
    output->config.outgoing_if[sizeof(output->config.outgoing_if) - 1] = '\0';
    strncpy(output->sap_state.config.outgoing_if, if_addr, sizeof(output->sap_state.config.outgoing_if) - 1);
    output->sap_state.config.outgoing_if[sizeof(output->sap_state.config.outgoing_if) - 1] = '\0';
    if (aes67_socket >= 0 && output->config.outgoing_if[0] != '\0') {
        struct in_addr ifa; ifa.s_addr = inet_addr(output->config.outgoing_if);
        if (ifa.s_addr != INADDR_NONE) {
            setsockopt(aes67_socket, IPPROTO_IP, IP_MULTICAST_IF, &ifa, sizeof(ifa));
        }
    }
    return 0;
}

int aes67_output_set_multicast_loopback(aes67_output_t* output, bool enable) {
    if (!output) return -1;
    output->config.multicast_loopback = enable;
    int loop = enable ? 1 : 0;
    if (aes67_socket >= 0) {
        setsockopt(aes67_socket, IPPROTO_IP, IP_MULTICAST_LOOP, &loop, sizeof(loop));
    }
    return 0;
}

int aes67_output_set_packet_duration(aes67_output_t* output, float duration_ms) {
    if (!output) return -1;
    
    // Valider la durée (0.125ms à 4.0ms)
    if (duration_ms < 0.125f || duration_ms > 4.0f) {
        fprintf(stderr, "AES67: Durée paquet invalide: %.3fms (doit être entre 0.125 et 4.0ms)\n", duration_ms);
        return -1;
    }
    
    output->config.packet_duration_ms = duration_ms;
    
    // Recalculer la taille des buffers si l'instance est initialisée
    if (output->initialized) {
        size_t samples_per_buffer = (size_t)(output->config.sample_rate * duration_ms / 1000.0f);
        output->samples_per_packet = samples_per_buffer;
        
        printf("AES67: Durée paquet configurée à %.3fms (%zu échantillons)\n", 
               duration_ms, samples_per_buffer);
    }
    
    return 0;
}