#ifndef CONNECTIVITY_H_
#define CONNECTIVITY_H_

#include <vector>
#include <string>
#include "NetworkMgrMain.h"
/*
 * returns connectivity test endpoints as a vector of strings
 * endpoints are read from the file /opt/persistent/connectivity_test_endpoints
 * - this file must list endpoints separated by whitespace or newline
 * - if this file is empty or has only spaces/tabs, defaults will be populated
 */

#define DEFAULT_MONITOR_THREAD_INTERVAL        5 // 5 sec IARM timeout
#define DEFAULT_MONITOR_THREAD_ENABLED         0
#define TEST_CONNECTIVITY_DEFAULT_TIMEOUT_MS   4000

typedef enum _nsm_connectivity_httpcode_t {
    HttpStatus_respose_error                 = 99,
    HttpStatus_200_OK                        = 200,
    HttpStatus_204_No_Content                = 204,
    HttpStatus_301_Moved_Permanentl          = 301,
    HttpStatus_302_Found                     = 302,     // captive portal
    HttpStatus_307_Temporary_Redirect        = 307,
    HttpStatus_308_Permanent_Redirect        = 308,
    HttpStatus_403_Forbidden                 = 403,
    HttpStatus_404_Not_Found                 = 404,
    HttpStatus_511_Authentication_Required   = 511      // captive portal RFC 6585
}nsm_connectivity_httpcode_t;

bool testInternetConnectivity(long timeout_ms, short ipversion);
NSM_InternetState_t getInternetConnectivityState(char *captive_portal, short ipversion);
void setEndpoints(const std::vector<std::string>& endpoints);
void startMonitorConnectivity(int interval);
void stopMonitorConnectivity();
void signalConnectivityTestThrd();
void initializeInternetConnectivityTest();

bool test_connectivity(long timeout_ms); // test_connectivity binary
#endif /* CONNECTIVITY_H_ */
