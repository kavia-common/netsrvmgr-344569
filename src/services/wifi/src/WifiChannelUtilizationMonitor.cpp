#include "WifiChannelUtilizationMonitor.h"
#include "logging.h"
#include "libIBus.h"
#include "pwrMgr.h"
#include "netsrvmgrUtiles.h"

extern "C" {
#include "wifi_common_hal.h"
}

#include <unistd.h>
#include <string>

#ifdef ENABLE_NLMONITOR
#include "netlinkifc.h"
#endif //ENABLE_NLMONITOR

WifiChannelUtilizationMonitor& WifiChannelUtilizationMonitor::getInstance()
{
    LOG_ENTRY_EXIT;
    static WifiChannelUtilizationMonitor instance;
    return instance;
}

WifiChannelUtilizationMonitor::WifiChannelUtilizationMonitor()
{
    LOG_ENTRY_EXIT;

    int ret = 0;

    pthread_mutex_init(&mutex, NULL);

    pthread_condattr_t condAttr;
    pthread_condattr_init(&condAttr);
    if (0 != (ret = pthread_condattr_setclock(&condAttr, CLOCK_MONOTONIC)))
        LOG_ERR("pthread_condattr_setclock returned %d", ret);
    if (0 != (ret = pthread_cond_init(&cond, &condAttr)))
        LOG_ERR("pthread_cond_init returned %d", ret);

    pthread_attr_t attr;
    pthread_attr_init(&attr);
    // pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_create(&thread, &attr, &run, this);
    pthread_attr_destroy(&attr);
}

WifiChannelUtilizationMonitor::~WifiChannelUtilizationMonitor()
{
    LOG_ENTRY_EXIT;
    pthread_cond_destroy(&cond);
    pthread_mutex_destroy(&mutex);
}

void* WifiChannelUtilizationMonitor::run(void* arg)
{
    LOG_ENTRY_EXIT;
    ((WifiChannelUtilizationMonitor*) arg)->run();
    return NULL;
}

void WifiChannelUtilizationMonitor::run()
{
    LOG_ENTRY_EXIT;
    LOG_INFO("Started WifiChannelUtilizationMonitor");

    // wait 10s on startup to allow a wifi scan to occur and get new wifi survey dump data
    sleep(10);

    struct timespec ts;
    while (true)
    {
        if (0 != logWifiChannelUtilization())
            LOG_ERR("Failed to get wifi channel utilization");

        pthread_mutex_lock(&mutex);
        clock_gettime(CLOCK_MONOTONIC, &ts);
        ts.tv_sec += LOGGING_PERIOD_IN_SECONDS;
        while (true)
            if (ETIMEDOUT == pthread_cond_timedwait(&cond, &mutex, &ts))
                break;
        pthread_mutex_unlock(&mutex);
    }
}

int WifiChannelUtilizationMonitor::logWifiChannelUtilization()
{
    const char *wifi_interface_str = getenv("WIFI_INTERFACE");
    if (wifi_interface_str == NULL)
    {
        LOG_ERR("WIFI_INTERFACE is NULL");
        return -1;
    }

    /* Start the WiFi scan only if
     * 1. WiFi interface is UP, and
     * 2. Device is in standby */
#ifdef ENABLE_NLMONITOR
    std::string wifi_interface (wifi_interface_str);
    iface_info wifi_interface_info;
    if (NetLinkIfc::get_instance()->getInterface(wifi_interface, wifi_interface_info) == false)
    {
        LOG_ERR("Wi-Fi interface %s does not exist", wifi_interface.c_str());
        return -1;
    }
    if (wifi_interface_info.m_if_flags & IFF_UP == 0)
    {
        LOG_ERR("Wi-Fi interface is not up");
        return -1;
    }
#endif

    IARM_Bus_PWRMgr_GetPowerState_Param_t param;
    IARM_Result_t res = IARM_Bus_Call(IARM_BUS_PWRMGR_NAME, IARM_BUS_PWRMGR_API_GetPowerState, (void*) &param, sizeof(param));
    if (res != IARM_RESULT_SUCCESS)
        LOG_ERR("Not performing scan. Failed to get power state. error code %d", res);
    else if (param.curState != IARM_BUS_PWRMGR_POWERSTATE_STANDBY && param.curState != IARM_BUS_PWRMGR_POWERSTATE_STANDBY_LIGHT_SLEEP)
        LOG_INFO("Not performing scan. Device is in non-standby power state %d", param.curState);
    else
    {
        LOG_INFO("Performing scan. Device is in standby power state %d", param.curState);
        runWifiChannelUtilizationScan();
    }

    static const int LOG_BUFFER_SIZE = 2048;
    char wifiChannelUtilLog[LOG_BUFFER_SIZE] = {0};
    if (!netSrvMgrUtiles::getCommandOutput("/lib/rdk/get_wifi_channel_utilization.sh", wifiChannelUtilLog, LOG_BUFFER_SIZE))
    {
        LOG_ERR("Error in getting wifi channel utilization");
        return -1;
    }

    LOG_INFO("TELEMETRY_WIFI_CHANNEL_UTILIZATION: %s", wifiChannelUtilLog);

#ifdef USE_TELEMETRY_2_0
    telemetry_event_s((char *)"WIFIV_INFO_HAL_WiFiChannelUtilization_split", wifiChannelUtilLog);
#endif // #ifdef USE_TELEMETRY_2_0

    return 0;
}

void WifiChannelUtilizationMonitor::runWifiChannelUtilizationScan()
{
    static const int MAX_TRIES = 3;
    static const int DELAY_SECONDS = 5;

    int i = 0;
    while (++i <= MAX_TRIES && 0 != wifi_waitForScanResults())
        sleep(DELAY_SECONDS);

    if (i > MAX_TRIES)
        LOG_ERR("Wpa supplicant scan command failed after %d tries", MAX_TRIES);
    else
        LOG_INFO("Wpa supplicant scan command is successful");
}
