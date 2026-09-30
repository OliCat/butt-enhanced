#ifndef WEB_API_H
#define WEB_API_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>

// Start the Web API server
int web_api_start(int port);

// Stop the Web API server
void web_api_stop(void);

// Check if the server is running
bool web_api_is_running(void);

// Get the current authentication token (generated at startup)
const char* web_api_get_token(void);

#ifdef __cplusplus
}
#endif

#endif // WEB_API_H
