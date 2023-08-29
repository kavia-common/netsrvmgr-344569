#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <iostream>
#ifdef ENABLE_IARM
#include <signal.h>
#include "libIBus.h"
#include "libIBusDaemon.h"
#include "wifiSrvMgrIarmIf.h"
#include "netsrvmgrIarm.h"
#endif
#include "NetworkMgrMain.h"
#include "logging.h"
#include "connectivity.h"
#define NM_MGR_WIFI_CLIENT "NetworkMgrWiFiClientApps"
#ifdef SAFEC_RDKV
#include "safec_lib.h"
#else
#define STRCPY_S(dest,size,source)                    \
        strcpy(dest, source);
#endif

int Net_Srv_Reg_Events = false;

enum option {
    Exit,
    Test_isConnectedToInternet,
    Test_getInternetConnectionState,
    Test_monitorConnectivity,
    Test_stopConnectivityMonitoring,
    Test_nm_registerForEvents,
    Test_nm_unregisterForEvents
};

struct { option number; const char* name; } options[] =
{
        { Test_isConnectedToInternet, "isConnectedToInternet" },
        { Test_getInternetConnectionState, "getInternetConnectionState" },
        { Test_monitorConnectivity, "startConnectivityMonitoring" },
        { Test_stopConnectivityMonitoring, "stopConnectivityMonitoring" },
        { Test_nm_registerForEvents, "Test_nm_registerForEvents" },
        { Test_nm_unregisterForEvents, "Test_nm_unregisterForEvents" },
        { Exit, "Exit" }
};

static bool user_answers_yes_to(const char* question)
{
    char answer;
    std::cout << "\n" << question << " (y/n) ";
    std::cin >> answer;
    return answer == 'y' || answer == 'Y';
}

#ifdef ENABLE_IARM
static void _eventHandler_nm_mgr(const char *owner, IARM_EventId_t eventId, void *data, size_t len)
{
    if (strcmp(owner, IARM_BUS_NM_SRV_MGR_NAME) != 0)
    {
        printf ("ERROR - nm_mgr unexpected event: owner %s, eventId: %d, data: %p, size: %d.\n", owner, (int)eventId, data, len);
        return;
    }
    if (data == nullptr || len == 0)
    {
        printf ("ERROR - event with NO DATA: eventId: %d, data: %p, size: %d.\n", (int)eventId, data, len);
        return;
    }

    if( IARM_BUS_NETWORK_MANAGER_EVENT_INTERNET_CONNECTION_CHANGED == eventId)
    {
        std::cout <<"IARM_BUS_NETWORK_MANAGER_EVENT_INTERNET_CONNECTION_CHANGED  event!" <<std::endl;
    }
}
#endif //#ifdef ENABLE_IARM

static void _monitorConnectivity()
{
#ifdef ENABLE_IARM
    IARM_Result_t retVal = IARM_RESULT_SUCCESS;
    IARM_BUS_NetSrvMgr_Iface_InternetConnectivityStatus_t param;
    printf("[%s] Entering...\r\n", __FUNCTION__);
    memset(&param, 0, sizeof(param));

    param.monitorConnectivity = user_answers_yes_to("Press Y/y for enable Connctivity Monitor");
    if (param.monitorConnectivity) {
        long answer;
        std::cout << "Enter connectivity monitor interval in sec\n";
        std::cin >> answer;
        param.monitorInterval = answer;
        std::cout << "monitorInterval set to "<<answer<< "sec\n";
        retVal = IARM_Bus_Call(IARM_BUS_NM_SRV_MGR_NAME, IARM_BUS_NETSRVMGR_API_startConnectivityMonitoring, (void *)&param, sizeof(param));
    }

    if(retVal == IARM_RESULT_SUCCESS)    {
        printf("[%s] to \'%d\'.  \n", IARM_BUS_NETSRVMGR_API_startConnectivityMonitoring, param.monitorConnectivity);
    }
    printf("[%s] Exiting..\r\n", __FUNCTION__);
#endif
}

static void _stopConnectivityMonitoring()
{
#ifdef ENABLE_IARM
    IARM_Result_t retVal = IARM_RESULT_SUCCESS;
    IARM_BUS_NetSrvMgr_Iface_InternetConnectivityStatus_t param;
    printf("[%s] Entering...\r\n", __FUNCTION__);
    memset(&param, 0, sizeof(param));

    bool disable = user_answers_yes_to("Press Y/y for disable Connctivity Monitor");
    if(disable) 
    {
        param.monitorConnectivity = false;
        retVal = IARM_Bus_Call(IARM_BUS_NM_SRV_MGR_NAME, IARM_BUS_NETSRVMGR_API_stopConnectivityMonitoring, (void *)&param, sizeof(param));
    }

    if(retVal == IARM_RESULT_SUCCESS)    {
        printf("[%s] to \'%d\'.  \n", IARM_BUS_NETSRVMGR_API_stopConnectivityMonitoring, !param.monitorConnectivity);
    }
    printf("[%s] Exiting..\r\n", __FUNCTION__);
#endif
}

static void _getInternetConnectionState()
{
#ifdef ENABLE_IARM
    IARM_Result_t retVal = IARM_RESULT_SUCCESS;
    IARM_BUS_NetSrvMgr_Iface_InternetConnectivityStatus_t param;

    printf("[%s] Entering...\r\n", __FUNCTION__);

    memset(&param, 0, sizeof(param));

    retVal = IARM_Bus_Call(IARM_BUS_NM_SRV_MGR_NAME, IARM_BUS_NETSRVMGR_API_getInternetConnectionState, (void *)&param, sizeof(param));

    if(IARM_RESULT_SUCCESS == retVal) {
        std::cout << "connectivity status : " << param.connectivityState << std::endl;
        std::cout << "captive portal URI : " << param.captivePortalURI << std::endl;
    }

    printf("[%s] Exiting..\r\n", __FUNCTION__);
#endif
}

static void _isConnectedToInternet()
{
#ifdef ENABLE_IARM
    IARM_Result_t retVal = IARM_RESULT_SUCCESS;
    IARM_BUS_NetSrvMgr_isConnectedInternet_t param;
    param.isconnected = false;

    printf("[%s] Entering...\r\n", __FUNCTION__);

    retVal = IARM_Bus_Call(IARM_BUS_NM_SRV_MGR_NAME, IARM_BUS_NETSRVMGR_API_isConnectedToInternet, (void *)&param, sizeof(param));

    printf("\n***********************************");
    printf("\n \"%s\", status: \"%s\"", IARM_BUS_NETSRVMGR_API_isConnectedToInternet, ((retVal == IARM_RESULT_SUCCESS && param.isconnected)?"true":"false"));
    printf("\n***********************************\n");
    printf("%s \n", (param.isconnected)?"Connected to internet.":"Not connected to internet.");
    printf("[%s] Exiting..\r\n", __FUNCTION__);
#endif
}

#ifdef ENABLE_IARM
#define IARM_CHECK(FUNC) { \
    if ((res = FUNC) != IARM_RESULT_SUCCESS) { \
        printf("IARM %s: %s\n", #FUNC, \
            res == IARM_RESULT_INVALID_PARAM ? "invalid param" : ( \
            res == IARM_RESULT_INVALID_STATE ? "invalid state" : ( \
            res == IARM_RESULT_IPCCORE_FAIL ? "ipcore fail" : ( \
            res == IARM_RESULT_OOM ? "oom" : "unknown")))); \
    } \
    else \
    { \
        printf("IARM %s: success\n", #FUNC); \
    } \
}
#endif //#ifdef ENABLE_IARM

static void NET_MGR_unregisterForEvents()
{
#ifdef ENABLE_IARM
    printf("[%s] Entering...\r\n", __FUNCTION__);

    if (!Net_Srv_Reg_Events)
    {
        printf("[%s] Already unregistered\n", __FUNCTION__);
    }
    else
    {
        IARM_Result_t res;

        IARM_CHECK( IARM_Bus_UnRegisterEventHandler(IARM_BUS_NM_SRV_MGR_NAME, IARM_BUS_NETWORK_MANAGER_EVENT_INTERNET_CONNECTION_CHANGED) );

        Net_Srv_Reg_Events = false;
    }

    printf("[%s] Exiting..\r\n", __FUNCTION__);
#endif
}

static void NET_MGR_registerForEvents()
{
    #ifdef ENABLE_IARM
    printf("[%s] Entering...\r\n", __FUNCTION__);

    if (Net_Srv_Reg_Events)
    {
        printf("[%s] Already registered\n", __FUNCTION__);
    }
    else
    {
        Net_Srv_Reg_Events = true;

        IARM_Result_t res;
        IARM_CHECK( IARM_Bus_RegisterEventHandler(IARM_BUS_NM_SRV_MGR_NAME, IARM_BUS_NETWORK_MANAGER_EVENT_INTERNET_CONNECTION_CHANGED, _eventHandler_nm_mgr) );

    }
    printf("[%s] Exiting..\r\n", __FUNCTION__);
#endif
}


static void cleanup()
{
#ifdef ENABLE_IARM
  NET_MGR_unregisterForEvents();
#endif //#ifdef ENABLE_IARM
    return;
}
void signal_handler (int sigNum)
{
#ifdef ENABLE_IARM
    printf ("%s(): Received signal %d \n",__FUNCTION__, sigNum);

    cleanup();
    
    exit(0);

#endif //#ifdef ENABLE_IARM
}

int main()
{
#ifdef ENABLE_IARM
    int input;
    bool loop = true;
    IARM_Result_t retVal = IARM_RESULT_SUCCESS;
//    printf("[%s] Starting \'%s\' Client.\r\n", __FUNCTION__, IARM_BUS_NM_SRV_MGR_NAME);

        /* Signal handler */
    signal (SIGHUP, signal_handler);
    signal (SIGINT, signal_handler);
    signal (SIGQUIT, signal_handler);
    signal (SIGTERM, signal_handler);

    IARM_Bus_Init(NM_MGR_WIFI_CLIENT);
    IARM_Bus_Connect();

    do
    {
        printf("\n==================================================================\n");
        printf("*****	Network Mgr: Execute connectivity test Api's		****	");
        printf("\n==================================================================\n");
        for (int n = sizeof(options)/sizeof(options[0]), i = 0; i < n; i++)
            printf( "%d. %s\n", options[i].number, options[i].name);
        printf( "\n==================================================================\n");
        printf( "\n Selection: " );
        std::cin >> input;

        /* Get/Set RPC handler*/
        switch (input) {
            case Test_isConnectedToInternet:
                _isConnectedToInternet();
                break;
            case Test_getInternetConnectionState:
                _getInternetConnectionState();
                break;
            case Test_monitorConnectivity:
                _monitorConnectivity();
                break;
            case Test_stopConnectivityMonitoring:
                _stopConnectivityMonitoring();
                break;
            case Test_nm_registerForEvents:
                NET_MGR_registerForEvents();
                break;
            case Test_nm_unregisterForEvents:
                NET_MGR_unregisterForEvents();
                break;
            default:
                loop = false;
                printf( "Wrong Input..., try again.\n" );
                break;
        }
    } while (loop);

    cleanup();

    IARM_Bus_Disconnect();
    IARM_Bus_Term();
//    printf("[%s] Exiting... \'%s\' Client Exiting\r\n", __FUNCTION__, IARM_BUS_NM_SRV_MGR_NAME );

#endif
}
