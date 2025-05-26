#include <unistd.h>
#include <errno.h>
#include <string.h>
#include <stdlib.h>
#include <vector>
#include <string>
#include <fstream>
#include <algorithm>
#include <time.h>
#include <curl/curl.h>
#include <atomic>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <map>

#include "libIBus.h"
#include "libIARM.h"
#include "libIARMCore.h"
#include "NetworkMgrMain.h"
#include "netsrvmgrIarm.h"
#include "connectivity.h"
#include "logging.h"
#include "rdk_logger_milestone.h"

extern netMgrConfigProps confProp;

std::map<NSM_InternetState_t, const char*> InternetStateNames = {
    {NO_INTERNET, "NO_INTERNET"},
    {LIMITED_INTERNET, "LIMITED_INTERNET"},
    {CAPTIVE_PORTAL, "CAPTIVE_PORTAL"},
    {FULLY_CONNECTED, "FULLY_CONNECTED"}
};


static std::vector<std::string> g_endpoints { "http://clients3.google.com/generate_204"};

std::thread monitorThrd;
std::thread signalThrd;
std::condition_variable cv_monitor;
std::mutex mtx_monitor;   // for conditional varibales
std::mutex endpointMutex; // mutex for endpoints vector

std::atomic<int> gPrevInternetState = -1;
std::atomic<int> gSignalCount(0);
std::atomic<int> gMonitorInterval(30); // default monitor interval 30 sec
std::atomic<bool> gIsSignalThrdRunning(false);
std::atomic<bool> gIsMonitorThrdRunning(false);

static std::vector<std::string> get_endpoints()
{
    LOG_ENTRY_EXIT;
    const std::lock_guard<std::mutex> lock(endpointMutex);
    std::vector<std::string> endpoints;
    for (auto endpoint : g_endpoints)
    {
        endpoints.push_back(endpoint);
    }
    return endpoints;
}

void setEndpoints(const std::vector<std::string>& endpoints)
{
    LOG_ENTRY_EXIT;
    const std::lock_guard<std::mutex> lock(endpointMutex);
    g_endpoints.clear();
    for (auto endpoint : endpoints)
    {
        g_endpoints.push_back(endpoint);
        LOG_INFO("endpoint = %s",endpoint.c_str());
    }
    LOG_INFO("endpoint size = %ld", g_endpoints.size());
}

static long current_time ()
{
    struct timespec ts;
    clock_gettime (CLOCK_MONOTONIC, &ts);
    return (ts.tv_sec * 1000) + (ts.tv_nsec / 1000000);
}

static NSM_InternetState_t checkResponseCode(const std::vector<int> &responses)
{
    nsm_connectivity_httpcode_t http_response_code = HttpStatus_respose_error;
    NSM_InternetState_t InternetConnectionState = NO_INTERNET;

    int size = responses.size();
    for (const auto& response : responses)
        LOG_DBG("response code = %d ", response);

    if (size == 1)
    {
         http_response_code = static_cast<nsm_connectivity_httpcode_t> (responses[0]);
    }
    else if (size == 2)
    {
         if (responses[0] == responses[1])
            http_response_code = static_cast<nsm_connectivity_httpcode_t> (responses[0]);
    }
    else if (size >= 3)
    {
        for (int i = 0; i < 2; i++) {

            int count = 1;
            for (int index = 1 + i; index < size; index++) {
                if (responses[i] == responses[index])
                    count++;
            }
            if (count >= size - 1) {
                http_response_code = static_cast<nsm_connectivity_httpcode_t> (responses[i]);
                break;
            }
        }
    }

    if ( http_response_code <= HttpStatus_respose_error )
    {
        LOG_ERR ("response code error = <%d> internet connection state = <%d>", http_response_code, InternetConnectionState);
        return InternetConnectionState;
    }

    switch(http_response_code)
    {
        case HttpStatus_200_OK:
            InternetConnectionState = LIMITED_INTERNET;
            break;
        case HttpStatus_204_No_Content:
            InternetConnectionState = FULLY_CONNECTED;
            break;
        case HttpStatus_302_Found:
        case HttpStatus_511_Authentication_Required:
            InternetConnectionState = CAPTIVE_PORTAL;
            break;
        default:
            InternetConnectionState = NO_INTERNET;
    }

    std::string error_str = "UNKNOWN";
    if (InternetStateNames.find(InternetConnectionState) != InternetStateNames.end())
    {
      error_str = InternetStateNames[InternetConnectionState];
    }
    LOG_DBG ("Response code  = <%d> internet connection state = <%d> , State Description = <%s>", http_response_code, InternetConnectionState,error_str);

    return InternetConnectionState;
}

static size_t writeFunction(void* ptr, size_t size, size_t nmemb, std::string* data) {
#ifdef DBG_CURL_GET_RESPONSE
    LOG_DBG("%s",(char*)ptr);
#endif
    return size * nmemb;
}

static NSM_InternetState_t checkCurlResponse(const std::vector<std::string> &endpoints, char *c_portal, long timeout_ms, short ipversion=0)
{
    LOG_ENTRY_EXIT;

    long deadline = current_time() + timeout_ms, time_now = 0, time_earlier = 0;

    if(endpoints.size() < 1) {
        LOG_ERR("endpoints size error ! ");
        return NO_INTERNET;
    }

    CURLM *curl_multi_handle = curl_multi_init();
    if (!curl_multi_handle)
    {
        LOG_ERR("curl_multi_init returned NULL");
        return NO_INTERNET;
    }

    CURLMcode mc;
    std::vector<CURL*> curl_easy_handles;
    std::vector<int> http_responses;
    struct curl_slist *chunk = NULL;
    chunk = curl_slist_append(chunk, "Cache-Control: no-cache, no-store");
    chunk = curl_slist_append(chunk, "Connection: close");
    for (const auto& endpoint : endpoints)
    {
        CURL *curl_easy_handle = curl_easy_init();
        if (!curl_easy_handle)
        {
            LOG_ERR("endpoint = <%s> curl_easy_init returned NULL", endpoint.c_str());
            continue;
        }
        curl_easy_setopt(curl_easy_handle, CURLOPT_URL, endpoint.c_str());
        curl_easy_setopt(curl_easy_handle, CURLOPT_PRIVATE, endpoint.c_str());
        /* set our custom set of headers */
        curl_easy_setopt(curl_easy_handle, CURLOPT_HTTPHEADER, chunk);
        curl_easy_setopt(curl_easy_handle, CURLOPT_USERAGENT, "RDKCaptiveCheck/1.0");
        curl_easy_setopt(curl_easy_handle, CURLOPT_HTTPGET, 1L);
        curl_easy_setopt(curl_easy_handle, CURLOPT_WRITEFUNCTION, writeFunction);
        curl_easy_setopt(curl_easy_handle, CURLOPT_TIMEOUT_MS, deadline - current_time());
        if ((ipversion == CURL_IPRESOLVE_V4) || (ipversion == CURL_IPRESOLVE_V6))
            curl_easy_setopt(curl_easy_handle, CURLOPT_IPRESOLVE, ipversion);
        if (rdk_dbg_enabled(LOG_NMGR, RDK_LOG_DEBUG) == TRUE || rdk_dbg_enabled(LOG_NMGR, RDK_LOG_TRACE2) == TRUE)
            curl_easy_setopt(curl_easy_handle, CURLOPT_VERBOSE, 1L);
        if (CURLM_OK != (mc = curl_multi_add_handle(curl_multi_handle, curl_easy_handle)))
        {
            LOG_ERR("endpoint = <%s> curl_multi_add_handle returned %d (%s)", endpoint.c_str(), mc, curl_multi_strerror(mc));
            curl_easy_cleanup(curl_easy_handle);
            continue;
        }
        curl_easy_handles.push_back(curl_easy_handle);
    }

    int handles, msgs_left;
    char *url = nullptr;

#if LIBCURL_VERSION_NUM < 0x074200
    int numfds, repeats = 0;
#endif
    char *endpoint;

    while (1)
    {
        if (CURLM_OK != (mc = curl_multi_perform(curl_multi_handle, &handles)))
        {
            LOG_ERR("curl_multi_perform returned %d (%s)", mc, curl_multi_strerror(mc));
            break;
        }

        for (CURLMsg *msg; NULL != (msg = curl_multi_info_read(curl_multi_handle, &msgs_left)); )
        {
            long response_code = -1;
            if (msg->msg != CURLMSG_DONE)
                continue;
            if (CURLE_OK == msg->data.result) {
                curl_easy_getinfo(msg->easy_handle, CURLINFO_PRIVATE, &endpoint);
                if (curl_easy_getinfo(msg->easy_handle, CURLINFO_RESPONSE_CODE, &response_code) == CURLE_OK)  {
                    LOG_DBG("endpoint = <%s> response code <%ld>",endpoint, response_code);
                    if (HttpStatus_302_Found == response_code) {
                        if ( (curl_easy_getinfo(msg->easy_handle, CURLINFO_REDIRECT_URL, &url) == CURLE_OK) && url != nullptr) {
                            LOG_DBG("captive portal found !!!");
                            if (c_portal != NULL)
                               strncpy(c_portal, url, CAPTIVEPORTAL_MAX_LEN-1);
                        }
                    }
                }
             }
             else
                LOG_ERR("endpoint = <%s> error = %d (%s)", endpoint, msg->data.result, curl_easy_strerror(msg->data.result));
            http_responses.push_back(response_code);
        }

        time_earlier = time_now;
        time_now = current_time();
        if (handles == 0 || time_now >= deadline)
            break;
#if LIBCURL_VERSION_NUM < 0x074200
        if (CURLM_OK != (mc = curl_multi_wait(curl_multi_handle, NULL, 0, deadline - time_now, &numfds)))
        {
            LOG_ERR("curl_multi_wait returned %d (%s)", mc, curl_multi_strerror(mc));
            break;
        }
        if (numfds == 0)
        {
            repeats++;
            if (repeats > 1)
                usleep(10*1000); /* sleep 10 ms */
        }
        else
            repeats = 0;
#else
        if (CURLM_OK != (mc = curl_multi_poll(curl_multi_handle, NULL, 0, deadline - time_now, NULL)))
        {
            LOG_ERR("curl_multi_poll returned %d (%s)", mc, curl_multi_strerror(mc));
            break;
        }
#endif
    }
    if (endpoints.size() != http_responses.size() ) {
        LOG_INFO("endpoints count = %ld response count %ld, handles = %d, deadline = %ld, time_now = %ld, time_earlier = %ld",
            endpoints.size(),http_responses.size(), handles, deadline, time_now, time_earlier);
    }

    for (const auto& curl_easy_handle : curl_easy_handles)
    {
        curl_easy_getinfo(curl_easy_handle, CURLINFO_PRIVATE, &endpoint);
        LOG_DBG("endpoint = <%s> terminating attempt", endpoint);
        curl_multi_remove_handle(curl_multi_handle, curl_easy_handle);
        curl_easy_cleanup(curl_easy_handle);
    }
    curl_multi_cleanup(curl_multi_handle);
    /* free the custom headers */
    curl_slist_free_all(chunk);
    return checkResponseCode(http_responses);
}

void sendInternetStateChangeEvent()
{
    LOG_ENTRY_EXIT;
    static bool internetReadyNotified = false;

    NSM_InternetState_t currentInternetState = getInternetConnectivityState(NULL, 0);
    NSM_InternetState_t previousState = static_cast<NSM_InternetState_t> (gPrevInternetState.load());
    LOG_DBG("Prev Internet State %d to CurrentInternetState %d", gPrevInternetState.load(), currentInternetState);
    std::string preverr_str = "UNKNOWN";
    std::string curr_str = "UNKNOWN";
    if (InternetStateNames.find(previousState) != InternetStateNames.end())
    {
      preverr_str = InternetStateNames[previousState];
    }
  
    if (InternetStateNames.find(currentInternetState) != InternetStateNames.end())
    {
      curr_str = InternetStateNames[currentInternetState];
    }
  
    if(currentInternetState != gPrevInternetState)
    {
        LOG_INFO("Internet connection changed form %d to %d ", gPrevInternetState.load(), currentInternetState);
        LOG_INFO("Internet connection changed form %s to %s ", preverr_str, curr_str);
        gPrevInternetState = currentInternetState;

        if (currentInternetState == FULLY_CONNECTED && !internetReadyNotified) {
            logMilestone("INTERNET_FULLY_CONNECTED");
            internetReadyNotified = true;
        }
 
        if (IARM_RESULT_SUCCESS != IARM_Bus_BroadcastEvent(IARM_BUS_NM_SRV_MGR_NAME, (IARM_EventId_t)IARM_BUS_NETWORK_MANAGER_EVENT_INTERNET_CONNECTION_CHANGED, (void *)&currentInternetState, sizeof(currentInternetState)))
        {
            LOG_ERR("IARM_Bus_BroadcastEvent Error !");
        }
        else
        {
            LOG_INFO("IARM_BUS_NETWORK_MANAGER_EVENT_INTERNET_CONNECTION_CHANGED event!, state = %d", currentInternetState);
        }
    }
}

void testInternetConnectivityThrd() {
    LOG_ENTRY_EXIT;
    gIsSignalThrdRunning = true;
    for (int count = 0 ; count <= gSignalCount ; count++)
    {
        std::this_thread::sleep_for (std::chrono::seconds(3)); // reapeat in 3 sec
        LOG_DBG("checking internet state - %d", gSignalCount.load());
        sendInternetStateChangeEvent();
    }
    gIsSignalThrdRunning = false;
}

void signalConnectivityTestThrd()
{
    LOG_ENTRY_EXIT;
    static long lastCheckTime = 0;
    long currentTime = current_time();
    if ((current_time() - lastCheckTime) > 2000 ) // capture the signal 2s delay
    {
        if(gIsSignalThrdRunning)
        {
            gSignalCount++;
            LOG_DBG("siganal count changes - %d", gSignalCount.load());
        }
        else
        {
            if(signalThrd.joinable())
                signalThrd.join(); // wait for prev thrd to exit
            gSignalCount = 1;
            signalThrd = std::thread (testInternetConnectivityThrd); // starting new internet thread as detachable
        }
        lastCheckTime = current_time();
    }
}

void connectivityMonitorThrd()
{
    LOG_ENTRY_EXIT;
    gIsMonitorThrdRunning = true;
    while (gIsMonitorThrdRunning)
    {
        sendInternetStateChangeEvent();
        std::unique_lock<std::mutex> lck(mtx_monitor);
        if (cv_monitor.wait_for(lck,std::chrono::seconds(gMonitorInterval)) == std::cv_status::no_timeout)
        {
            LOG_DBG("monitor thrd got signal");
        }
        else
        {
            LOG_DBG("connectivity monitor %d sec timeout !", gMonitorInterval.load());
        }
    }
    LOG_INFO("stoping connectivity monitor thread");
}

void startMonitorConnectivity(int interval)
{
    LOG_ENTRY_EXIT;
    gMonitorInterval = interval;
    if (gIsMonitorThrdRunning)
    {
       // mtx_monitor.unlock();
        cv_monitor.notify_one(); //Notify to immediately change to new interval value
    }
    else
    {
        monitorThrd = std::thread (connectivityMonitorThrd);
    }
    LOG_DBG("connectivity monitor starts with %d sec", gMonitorInterval.load());
}

void stopMonitorConnectivity()
{
    LOG_ENTRY_EXIT;
    if (gIsMonitorThrdRunning)
    {
        gIsMonitorThrdRunning = false;
       // mtx_monitor.unlock();
        cv_monitor.notify_one(); //notify to exit

        if(monitorThrd.joinable())
            monitorThrd.join(); // wait until thread exit
    }
    else
    {
        LOG_INFO("connectivity monitor not yet started");
    }
}

bool testInternetConnectivity (long timeout_ms, short ipversion)
{
    LOG_ENTRY_EXIT;
    NSM_InternetState_t InternetState = checkCurlResponse (get_endpoints(), NULL, timeout_ms, ipversion);
    LOG_DBG("test_connectivity = %d ", InternetState);
    return (InternetState == FULLY_CONNECTED ? true: false);
}

bool test_connectivity (long timeout_ms)
{
    LOG_ENTRY_EXIT;
    NSM_InternetState_t InternetState = checkCurlResponse (get_endpoints(), NULL, timeout_ms);
    LOG_DBG("test_connectivity = %d ", InternetState);
    return (InternetState != NO_INTERNET ? true: false);
}

NSM_InternetState_t getInternetConnectivityState(char *captive_portal, short ipversion)
{
    LOG_ENTRY_EXIT;
    long timeout_ms = TEST_CONNECTIVITY_DEFAULT_TIMEOUT_MS; // using timeout = 2s ( < default IARM call timeout of 5s)
    return checkCurlResponse (get_endpoints(), captive_portal, timeout_ms, ipversion);
}

void initializeInternetConnectivityTest()
{
    LOG_ENTRY_EXIT;

    std::vector<std::string> endpoints;
    int ret = -1;

    for (int eCount = 0 ; eCount < CONNECTIVITY_ENDPOINT_MAX ; eCount++) // maximum 5 enpoints
    {
        if(strlen(confProp.connectivityConfig.endpoints[eCount]) > 3) //minimum url length 3
        {
            endpoints.push_back(confProp.connectivityConfig.endpoints[eCount]);
        }
    }

    if(endpoints.size() < 1)
    {
        LOG_WARN("NO endpoint found Default endpoints");
    }
    else
    {
        setEndpoints(endpoints);
    }

    if (confProp.connectivityConfig.enableMonitoring)
    {
        LOG_DBG("starting internet connectivity monitoring ! %d sec ", confProp.connectivityConfig.monitorInterval_sec);
        startMonitorConnectivity(confProp.connectivityConfig.monitorInterval_sec);
    }
}
