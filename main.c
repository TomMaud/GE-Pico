#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "lwip/pbuf.h"
#include "lwip/tcp.h"
#include "dhcpserver.h"
#include "dnsserver.h"
#include "PicoBeacon.h"
#include "htmlfile.h"


#define WIFI_AP_SSID "PicoWebServer"
#define WIFI_AP_PASS "pico12345"

#define HTTP_PORT 80
#define HTTPS_PORT 443

typedef struct
{
    const char *ptr;
    size_t left;
} http_state_t;

static bool parse_uint8_param(const char *request_line, const char *key, uint8_t *out)
{
    const char *p = strstr(request_line, key);
    if (!p) {
        return false;
    }

    p += strlen(key);
    // base 0 automatically handles both "0x8A" (hex) and "2" (decimal)
    unsigned long val = strtoul(p, NULL, 0);
    if (val > 0xFF) {
        return false;
    }

    *out = (uint8_t)val;
    return true;
}

static bool handle_request(const char *request_line)
{
    printf("%s\n", request_line);

    // GET /api/droid?yy=0x8A&zz=0x03
    if (strstr(request_line, "/api/droid") != NULL) {
        uint8_t yy = 0, zz = 0;
        if (parse_uint8_param(request_line, "yy=", &yy) &&
            parse_uint8_param(request_line, "zz=", &zz))
        {
            printf("[HTTP] Droid beacon: yy=0x%02X zz=0x%02X\n", yy, zz);
            droidbeacon(yy, zz);
            return true;
        }
        return false;
    }

    // GET /api/location?choice=0x05&variant=2
    if (strstr(request_line, "/api/location") != NULL) {
        uint8_t choice = 0, variant = 0;
        if (parse_uint8_param(request_line, "choice=", &choice) &&
            parse_uint8_param(request_line, "variant=", &variant))
        {
            printf("[HTTP] Location beacon: choice=0x%02X variant=%u\n", choice, variant);
            location(choice, (LocationVariant)variant);
            return true;
        }
        return false;
    }

    // GET /api/stop
    if (strstr(request_line, "/api/stop") != NULL) {
        printf("[HTTP] Stopping beacon\n");
        picobeacon_stop();
        return true;
    }

    return false;
}

static void http_close_connection(struct tcp_pcb *tpcb){
    if (tpcb != NULL){
        http_state_t *hs =(http_state_t *)tpcb->callback_arg;
        if (hs){
            free(hs);}
        tcp_arg(tpcb, NULL);
        tcp_sent(tpcb, NULL);
        tcp_recv(tpcb, NULL);
        tcp_err(tpcb, NULL);
        tcp_close(tpcb);
    }
}

static void http_err_callback(void *arg, err_t err){
    (void)err;
    http_state_t *hs = (http_state_t *)arg;
    if (hs){
        free(hs);
    }
}

static void http_send_data(struct tcp_pcb *tpcb, http_state_t *hs){

    while (hs->left > 0 && tcp_sndbuf(tpcb) > 0){
        uint16_t available = tcp_sndbuf(tpcb);
        uint16_t chunk_size = (available > 512) ? 512 : available;

        if (chunk_size > hs->left){chunk_size = (uint16_t)hs->left;}

        err_t err = tcp_write(tpcb, hs->ptr, chunk_size,0);

        if (err != ERR_OK){
            break;
        }

        hs->ptr += chunk_size;
        hs->left -= chunk_size;
    }
    tcp_output(tpcb);
}

static err_t http_sent_callback(void *arg, struct tcp_pcb *tpcb, uint16_t len){
    (void)len;
    http_state_t *hs = (http_state_t *)arg;

    if (hs && hs->left > 0){
        http_send_data(tpcb, hs);
    }
    else{
        http_close_connection(tpcb);
    }

    return ERR_OK;
}

static err_t http_recv_callback(void *arg, struct tcp_pcb *tpcb, struct pbuf *p, err_t err){
    (void)arg;
    if (p == NULL){
        http_close_connection(tpcb);
        return ERR_OK;
    }

    tcp_recved(tpcb, p->tot_len);

    if (err != ERR_OK){
        pbuf_free(p);
        http_close_connection(tpcb);
        return err;
    }

    char request_buffer[512];
    size_t copy_len = p->tot_len < sizeof(request_buffer) - 1 ? p->tot_len: sizeof(request_buffer) - 1;
    pbuf_copy_partial(p, request_buffer, copy_len, 0);
    request_buffer[copy_len] ='\0';
    pbuf_free(p);


    if (strstr(request_buffer,"hotspot-detect.html") || strstr(request_buffer,"generate_204") || strstr(request_buffer, "connecttest.txt" )){
        const char *apple_ok =
            "HTTP/1.1 200 OK\r\n"
            "Content-Type: text/html\r\n"
            "Content-Length: 51\r\n"
            "Connection: close\r\n"
            "\r\n"
            "<HTML><HEAD><TITLE>Connection Successful</TITLE></HEAD>"
            "<BODY>Successfully connected, go to magic.pico to control the magic</BODY></HTML>";

        tcp_write(tpcb, apple_ok, strlen(apple_ok),TCP_WRITE_FLAG_COPY);
        tcp_output(tpcb);
        http_close_connection(tpcb);
        return ERR_OK;
    }


    bool is_api = handle_request(request_buffer);
    if (is_api){
        const char *api_ok =
            "HTTP/1.1 200 OK\r\n"
            "Content-Type: application/json\r\n"
            "Content-Length: 8\r\n"
            "Connection: close\r\n"
            "\r\n"
            "{\"ok\":1}";

        tcp_write(tpcb, api_ok, strlen(api_ok), TCP_WRITE_FLAG_COPY);
        tcp_output(tpcb);
        http_close_connection(tpcb);
        return ERR_OK;
    }

    http_state_t *hs =(http_state_t *)malloc(sizeof(http_state_t));

    if (!hs){
        http_close_connection(tpcb);
        return ERR_MEM;
    }

    hs->ptr = HTTP_RESPONSE_BODY_TEMPLATE;
    hs->left = strlen(HTTP_RESPONSE_BODY_TEMPLATE);

    tcp_arg(tpcb, hs);

    tcp_err(tpcb, http_err_callback);
    tcp_sent(tpcb, http_sent_callback);

    char headers[128];

    int header_len = snprintf(headers,sizeof(headers),"HTTP/1.1 200 OK\r\n" 
        "Content-Type: text/html\r\n"
        "Content-Length: %zu\r\n"
        "Connection: close\r\n"
        "\r\n", hs->left);

    tcp_write(tpcb, headers, header_len, TCP_WRITE_FLAG_COPY);
    http_send_data(tpcb, hs);
    return ERR_OK;
}

static err_t https_accept_callback(void *arg, struct tcp_pcb *newpcb, err_t err){
    (void)arg;
    (void)err;

    if (newpcb != NULL){
        tcp_abort(newpcb);
    }

    return ERR_ABRT;
}

static err_t http_accept_callback(void *arg, struct tcp_pcb *newpcb, err_t err){
    (void)arg;
    if (err != ERR_OK || newpcb == NULL){return ERR_VAL;}
    tcp_arg(newpcb, NULL);
    tcp_recv(newpcb, http_recv_callback);
    tcp_err(newpcb, http_err_callback);

    return ERR_OK;
}


static bool start_http_servers(void){
    struct tcp_pcb *pcb_80 = tcp_new();
    if (!pcb_80 || tcp_bind(pcb_80, IP_ADDR_ANY, HTTP_PORT) != ERR_OK){
        return false;
    }

    struct tcp_pcb *listen_80 = tcp_listen(pcb_80);
    if (!listen_80){
        return false;
    }

    tcp_accept(listen_80, http_accept_callback);

    struct tcp_pcb *pcb_443 = tcp_new();
    if (pcb_443 && tcp_bind(pcb_443, IP_ADDR_ANY, HTTPS_PORT) == ERR_OK){
        struct tcp_pcb *listen_443 = tcp_listen(pcb_443);
        if (listen_443){
            tcp_accept(listen_443, https_accept_callback);
        }
    }

    return true;
}


int main(void){

    stdio_init_all();
    sleep_ms(3000);

    if (cyw43_arch_init()){
        printf("cyw43_arch_init failed\n");
        return -1;
    }

    cyw43_arch_enable_ap_mode(WIFI_AP_SSID, WIFI_AP_PASS, CYW43_AUTH_WPA2_AES_PSK);



    ip4_addr_t gateway_ip;
    ip4_addr_t netmask;

    IP4_ADDR(&gateway_ip, 192, 168, 4, 1);

    IP4_ADDR(&netmask, 255, 255, 255, 0);

    netif_set_addr(&cyw43_state.netif[CYW43_ITF_AP], &gateway_ip, &netmask,&gateway_ip);

    netif_set_up(&cyw43_state.netif[CYW43_ITF_AP]);

    dhcp_server_t dhcp_server;
    dhcp_server_init(&dhcp_server, &cyw43_state.netif[CYW43_ITF_AP], &gateway_ip, &netmask);

    dns_server_t dns_server;
    dns_server_init(&dns_server, &cyw43_state.netif[CYW43_ITF_AP],&gateway_ip);

    if (!start_http_servers())
    {
        printf("Failed to start HTTP servers\n");
        return -1;
    }


    printf("Initialising PicoBeacon BLE advertiser...\n");
    picobeacon_init();


    while (!picobeacon_is_ready()){
        cyw43_arch_poll();
        sleep_ms(1);
    }


    while (true){
        cyw43_arch_poll();
        //magicpico_update();
        sleep_ms(1);
    }
    
}
