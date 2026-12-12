#pragma once

#include "DNSResolveQueue.h"
#include <map>

namespace WebCore {

class DNSResolveQueueSpiceOS final : public DNSResolveQueue {
    WTF_MAKE_TZONE_ALLOCATED(DNSResolveQueueSpiceOS);
public:
    void resolve(const String&, uint64_t, DNSCompletionHandler&&) final;
    void stopResolve(uint64_t) final;

private:
    void updateIsUsingProxy() final;
    void platformResolve(const String&) final;

    struct PendingRequest {
        uint64_t generation;
        DNSCompletionHandler completion;
    };
    std::map<uint64_t, PendingRequest> m_pending;
    uint64_t m_generation { 0 };
};

using DNSResolveQueuePlatform = DNSResolveQueueSpiceOS;

}
