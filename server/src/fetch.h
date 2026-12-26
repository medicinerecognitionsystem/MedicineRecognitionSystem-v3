// Fetches what the core asks for, with libcurl.
#pragma once

#include "medrec/labels.h"

// Waits request.delay_ms, then does a GET that takes at most request.timeout_ms
// in all: connecting, redirects and the body included. Certificates are checked.
// Safe from several threads; each keeps its connections open for the next request.
medrec::HttpAnswer fetch(const medrec::HttpRequest& request);
