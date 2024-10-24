#ifndef WIFICHANNELUTILIZATIONMONITOR_H_
#define WIFICHANNELUTILIZATIONMONITOR_H_

#include <pthread.h>

class WifiChannelUtilizationMonitor
{
public:
    static WifiChannelUtilizationMonitor& getInstance();

    WifiChannelUtilizationMonitor(const WifiChannelUtilizationMonitor&) = delete;
    void operator=(const WifiChannelUtilizationMonitor&) = delete;

private:
    static void* run(void* arg);

    WifiChannelUtilizationMonitor();
    ~WifiChannelUtilizationMonitor();

    void run();
    int logWifiChannelUtilization();
    void runWifiChannelUtilizationScan();

    static const int LOGGING_PERIOD_IN_SECONDS = 900; // 15 min

    pthread_t thread;
    pthread_mutex_t mutex;
    pthread_cond_t cond;
};
#endif /* WIFICHANNELUTILIZATIONMONITOR_H_ */
