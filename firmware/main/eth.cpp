// Ethernet: a W5500 on SPI. Its address switches WiFi off (wifi::suspend), and
// losing the link or the address switches it back on.
#include "eth.h"

#include <atomic>
#include <cstring>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_eth.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"

#include "wifi.h"

namespace eth {

static const char *TAG = "net";

static std::atomic<bool> g_link{false};
static portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;
static char g_ip[16] = "";

static void set_ip(const char *v)
{
    portENTER_CRITICAL(&g_mux);
    strlcpy(g_ip, v, sizeof(g_ip));
    portEXIT_CRITICAL(&g_mux);
}

static void event(void *, esp_event_base_t base, int32_t id, void *data)
{
    if (base == ETH_EVENT && id == ETHERNET_EVENT_CONNECTED) {
        g_link = true;
        ESP_LOGI(TAG, "Ethernet link up");
    } else if (base == ETH_EVENT && id == ETHERNET_EVENT_DISCONNECTED) {
        g_link = false;
        bool had_ip = !ip().empty();
        set_ip("");
        ESP_LOGW(TAG, "Ethernet link down");
        if (had_ip) wifi::suspend(false);
    } else if (base == IP_EVENT && id == IP_EVENT_ETH_GOT_IP) {
        auto *ev = static_cast<ip_event_got_ip_t *>(data);
        char text[16];
        snprintf(text, sizeof(text), IPSTR, IP2STR(&ev->ip_info.ip));
        set_ip(text);
        ESP_LOGI(TAG, "Ethernet up, IP %s", text);
        wifi::suspend(true);
    } else if (base == IP_EVENT && id == IP_EVENT_ETH_LOST_IP) {
        set_ip("");
        ESP_LOGW(TAG, "Ethernet lost its address");
        wifi::suspend(false);
    }
}

void start(const core::Settings &s)
{
    const core::EthPins &p = s.eth_pins;
    spi_host_device_t host = p.spi == 2 ? SPI2_HOST : SPI3_HOST;
    spi_bus_config_t bus = {};
    bus.mosi_io_num = p.mosi;
    bus.miso_io_num = p.miso;
    bus.sclk_io_num = p.sck;
    bus.quadwp_io_num = -1;
    bus.quadhd_io_num = -1;
    if (spi_bus_initialize(host, &bus, SPI_DMA_CH_AUTO) != ESP_OK) {
        ESP_LOGE(TAG, "Ethernet: SPI%d bus not available", p.spi);
        return;
    }
    if (p.irq >= 0) gpio_install_isr_service(0);    // may already be installed: fine

    spi_device_interface_config_t dev = {};
    dev.mode = 0;
    dev.clock_speed_hz = p.mhz * 1000 * 1000;
    dev.spics_io_num = p.cs;
    dev.queue_size = 20;
    eth_w5500_config_t w5500 = ETH_W5500_DEFAULT_CONFIG(host, &dev);
    w5500.int_gpio_num = p.irq;
    w5500.poll_period_ms = p.irq >= 0 ? 0 : 10;
    eth_mac_config_t mac_cfg = ETH_MAC_DEFAULT_CONFIG();
    eth_phy_config_t phy_cfg = ETH_PHY_DEFAULT_CONFIG();
    phy_cfg.reset_gpio_num = p.rst;
    esp_eth_mac_t *mac = esp_eth_mac_new_w5500(&w5500, &mac_cfg);
    esp_eth_phy_t *phy = esp_eth_phy_new_w5500(&phy_cfg);
    esp_eth_config_t cfg = ETH_DEFAULT_CONFIG(mac, phy);
    esp_eth_handle_t handle = nullptr;
    if (!mac || !phy || esp_eth_driver_install(&cfg, &handle) != ESP_OK) {
        ESP_LOGE(TAG, "Ethernet: no W5500 found (SPI%d, cs %d)", p.spi, p.cs);
        if (mac) mac->del(mac);
        if (phy) phy->del(phy);
        spi_bus_free(host);
        return;
    }
    // The W5500 has no address of its own: use the chip's Ethernet MAC.
    uint8_t addr[6];
    esp_read_mac(addr, ESP_MAC_ETH);
    esp_eth_ioctl(handle, ETH_CMD_S_MAC_ADDR, addr);

    esp_netif_config_t ncfg = ESP_NETIF_DEFAULT_ETH();
    esp_netif_t *netif = esp_netif_new(&ncfg);
    esp_netif_set_hostname(netif, s.hostname.c_str());
    esp_netif_attach(netif, esp_eth_new_netif_glue(handle));
    esp_event_handler_register(ETH_EVENT, ESP_EVENT_ANY_ID, event, nullptr);
    esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, event, nullptr);
    esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_LOST_IP, event, nullptr);
    if (esp_eth_start(handle) != ESP_OK) {
        ESP_LOGE(TAG, "Ethernet failed to start");
        return;
    }
    ESP_LOGI(TAG, "Ethernet started (W5500 on SPI%d, %s)", p.spi, p.irq >= 0 ? "interrupt" : "polled");
}

bool link_up() { return g_link; }

std::string ip()
{
    portENTER_CRITICAL(&g_mux);
    std::string v(g_ip);
    portEXIT_CRITICAL(&g_mux);
    return v;
}

}  // namespace eth
