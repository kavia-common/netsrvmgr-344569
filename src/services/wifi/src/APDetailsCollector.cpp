#include "APDetailsCollector.h"
#include "logging.h"
#include "sysMgr.h"

#include <cstring>
#include <libIBus.h>
#include <libIARMCore.h>
#include <cJSON.h>
#include <glib.h>

#ifdef SAFEC_RDKV
#include "safec_lib.h"
#else
#define MEMCPY_S(dest,dsize,source,ssize)      \
        memcpy(dest,source,ssize);
#endif

#define  _IARM_XUPNP_NAME                               "XUPnP" /*!< Method to Get the Xupnp Info */
#define  IARM_BUS_XUPNP_API_GetXUPNPDeviceInfo          "GetXUPNPDeviceInfo" /*!< Method to Get the Xupnp Info */

#define MODULE_NAME "WIFI_MODULE"

extern bool bShutdownWifi;

int APDetailsCollector::msgLength = 0;

APDetailsCollector& APDetailsCollector::getInstance()
{
    LOG_ENTRY_EXIT;
    static APDetailsCollector instance;
    return instance;
}

APDetailsCollector::APDetailsCollector() : signaled(false)
{
    LOG_ENTRY_EXIT;
    pthread_mutex_init(&mutex, NULL);
    pthread_cond_init(&cond, NULL);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_create(&thread, &attr, &run, this);
    pthread_attr_destroy(&attr);
}

APDetailsCollector::~APDetailsCollector()
{
    LOG_ENTRY_EXIT;
    pthread_cond_destroy(&cond);
    pthread_mutex_destroy(&mutex);
}

void APDetailsCollector::signal()
{
    LOG_ENTRY_EXIT;
    pthread_mutex_lock(&mutex);
    signaled = true;
    pthread_cond_signal(&cond);
    pthread_mutex_unlock(&mutex);
}

bool APDetailsCollector::getAPDetails(std::string& make, std::string& model, std::string& macAddr)
{
    LOG_ENTRY_EXIT;
    make = apMake;
    model = apModel;
    macAddr = apMACAddr;

    return (!apModel.empty() || !apMake.empty());
}

void APDetailsCollector::initiateAPDetailsCollection()
{
    LOG_ENTRY_EXIT;
    apMake.clear();
    apModel.clear();
    apMACAddr.clear();
    IARM_Bus_RegisterEventHandler(IARM_BUS_SYSMGR_NAME, IARM_BUS_SYSMGR_EVENT_XUPNP_DATA_UPDATE, _evtHandler);
}

void APDetailsCollector::_evtHandler(const char *owner, IARM_EventId_t eventId, void *data, size_t len)
{
    LOG_ENTRY_EXIT;
    if (strcmp(owner, IARM_BUS_SYSMGR_NAME) == 0)
    {
        switch (eventId)
        {
        case IARM_BUS_SYSMGR_EVENT_XUPNP_DATA_UPDATE:
        {
            IARM_Bus_SYSMgr_EventData_t *eventData = (IARM_Bus_SYSMgr_EventData_t *)data;
            msgLength = eventData->data.xupnpData.deviceInfoLength;
            LOG_INFO("[%s] Signal to fetch the data from upnp  %ld", MODULE_NAME, eventData->data.xupnpData.deviceInfoLength);
            getInstance().signal();
            break;
        }
        }
    }
}

void* APDetailsCollector::run(void *arg)
{
    LOG_ENTRY_EXIT;
    ((APDetailsCollector *)arg)->run();
    return NULL;
}

void APDetailsCollector::run()
{
    LOG_ENTRY_EXIT;
    while (true)
    {
        pthread_mutex_lock(&mutex);
        while (signaled == false)
            pthread_cond_wait(&cond, &mutex);
        signaled = false;
        pthread_mutex_unlock(&mutex);
        LOG_DBG("Received signal");

        if (bShutdownWifi || (fetchAPDetails() && !apModel.empty()  && !apMake.empty()))
            IARM_Bus_UnRegisterEventHandler(IARM_BUS_SYSMGR_NAME, IARM_BUS_SYSMGR_EVENT_XUPNP_DATA_UPDATE);
    }
}

bool APDetailsCollector::fetchAPDetails()
{
    LOG_ENTRY_EXIT;
    LOG_INFO("[%s] ***** Started fetching device data from upnp msg len = %d  ***** ", MODULE_NAME, msgLength);
    IARM_Bus_SYSMGR_GetXUPNPDeviceInfo_Param_t *param = NULL;
    IARM_Result_t ret = IARM_RESULT_SUCCESS;
    bool returnStatus = false;
    char apDetails[msgLength + 1];
    memset(&apDetails, 0, sizeof(apDetails));

    ret = IARM_Malloc(IARM_MEMTYPE_PROCESSLOCAL, sizeof(IARM_Bus_SYSMGR_GetXUPNPDeviceInfo_Param_t) + msgLength + 1, (void **)&param);
    if (ret != IARM_RESULT_SUCCESS)
    {
        LOG_ERR("[%s] IARM_BUS_XUPNP_API_GetXUPNPDeviceInfo , IARM_Malloc Failed ", MODULE_NAME);
        return returnStatus;
    }

    param->bufLength = msgLength;

    ret = IARM_Bus_Call(_IARM_XUPNP_NAME, IARM_BUS_XUPNP_API_GetXUPNPDeviceInfo,
                        (void *)param, sizeof(IARM_Bus_SYSMGR_GetXUPNPDeviceInfo_Param_t) + msgLength + 1);
    if (ret != IARM_RESULT_SUCCESS)
    {
        LOG_ERR("[%s] IARM_BUS_XUPNP_API_GetXUPNPDeviceInfo IARM failed in the fetch ", MODULE_NAME);
    }
    else
    {
        MEMCPY_S(apDetails, msgLength + 1, ((char *)param + sizeof(IARM_Bus_SYSMGR_GetXUPNPDeviceInfo_Param_t)), param->bufLength);
        apDetails[param->bufLength] = '\0';
        LOG_TRACE("[%s] apDetails %s", MODULE_NAME, apDetails);

        /* Parse the UPnP device information */
        returnStatus = parseAPDetails(apDetails);
    }
    IARM_Free(IARM_MEMTYPE_PROCESSLOCAL, param);
    return returnStatus;
}

bool APDetailsCollector::parseAPDetails(char *array)
{
    LOG_ENTRY_EXIT;
    cJSON *rootJson, *deviceFullData, *deviceData, *item;

    if (!array)
    {
        LOG_ERR("[%s] Device list is empty", MODULE_NAME);
        return false;
    }
    if (!(rootJson = cJSON_Parse(array)))
    {
        LOG_INFO("JSON is empty");
        return false;
    }
    if (!(deviceFullData = cJSON_GetObjectItem(rootJson, "xmediagateways")))
    {
        LOG_INFO("[%s] No AP Details to parse gwcount", MODULE_NAME);
        cJSON_Delete(rootJson);
        return false;
    }

    int deviceCount = cJSON_GetArraySize(deviceFullData);
    LOG_INFO("gateway count in json %d", deviceCount);

    for (int counter = 0; counter < deviceCount; counter++)
    {
        if (!(deviceData = cJSON_GetArrayItem(deviceFullData, counter)))
        {
            LOG_ERR("[%s] Failed to get XB details", MODULE_NAME);
            continue;
        }

        if ((item = cJSON_GetObjectItem(deviceData, "DevType")) && !g_strrstr(g_strstrip(item->valuestring), "XB"))
        {
            LOG_ERR("[%s] not a valid XB device %s", MODULE_NAME, item->valuestring);
            continue;
        }

        LOG_INFO("[%s] Device type  %s Device count %d", MODULE_NAME, item->valuestring, counter);

        if ((item = cJSON_GetObjectItem(deviceData, "make")) && item->valuestring)
            apMake = item->valuestring;
        if ((item = cJSON_GetObjectItem(deviceData, "modelClass")) && item->valuestring)
            apModel = item->valuestring;
        if ((item = cJSON_GetObjectItem(deviceData, "bcastMacAddress")) && item->valuestring)
            apMACAddr = item->valuestring;

        LOG_INFO("[%s] Device Make: %s Device Model: %s MAC Addr: %s", MODULE_NAME, apMake.c_str(),
                 apModel.c_str(), apMACAddr.c_str());
        break;
    }
    cJSON_Delete(rootJson);
    return true;
}
