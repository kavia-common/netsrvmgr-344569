#include <pthread.h>
#include <string>
#include <libIARM.h>

#ifndef APDETAILSCOLLECTOR_H
#define APDETAILSCOLLECTOR_H

class APDetailsCollector {
public:
    static APDetailsCollector& getInstance();

    APDetailsCollector(const APDetailsCollector&) = delete;
    void operator=(const APDetailsCollector&) = delete;

    void initiateAPDetailsCollection();
    bool getAPDetails(std::string& make, std::string& model, std::string& macAddr);
    void signal();

    static void _evtHandler(const char* owner, IARM_EventId_t eventId, void* data, size_t len);

private:
    static void* run(void* arg);

    APDetailsCollector();
    ~APDetailsCollector();

    void run();
    bool fetchAPDetails();
    bool parseAPDetails(char* array);

    std::string apMake;
    std::string apModel;
    std::string apMACAddr;

    pthread_t thread;
    pthread_mutex_t mutex;
    pthread_cond_t cond;
    bool signaled;
    static int msgLength;

};
#endif
