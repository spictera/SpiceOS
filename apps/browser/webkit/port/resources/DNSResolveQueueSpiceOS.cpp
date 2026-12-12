#include "config.h"
#include "DNSResolveQueueSpiceOS.h"

#include "SpiceOSDNS.h"
#include <wtf/CompletionHandler.h>
#include <wtf/MainThread.h>
#include <wtf/NeverDestroyed.h>
#include <wtf/TZoneMallocInlines.h>
#include <wtf/WorkQueue.h>

namespace WebCore {

WTF_MAKE_TZONE_ALLOCATED_IMPL(DNSResolveQueueSpiceOS);

static WorkQueue& spiceOSDNSWorker()
{
    static NeverDestroyed<Ref<WorkQueue>> queue(WorkQueue::create("org.webkit.SpiceOSDNS"_s));
    return queue.get();
}

static DNSAddressesOrError resolveSpiceOSHostname(const String& hostname)
{
    Vector<IPAddress> addresses;
    if (auto literal = IPAddress::fromString(hostname)) {
        addresses.append(*literal);
        return addresses;
    }

    auto utf8 = hostname.utf8();
    IPAddress::IPv4Address address { };
    if (!spiceOSResolveIPv4(utf8.legacyCStringPointer(), utf8.length(), address.bytes.data()))
        return makeUnexpected(DNSError::CannotResolve);

    addresses.append(IPAddress { address });
    return addresses;
}

void DNSResolveQueueSpiceOS::updateIsUsingProxy()
{
    m_isUsingProxy = false;
}

void DNSResolveQueueSpiceOS::platformResolve(const String& hostname)
{
    ++m_prefetchedHostnameCountForTesting;
    spiceOSDNSWorker().dispatch([this, hostname = hostname.isolatedCopy()] {
        resolveSpiceOSHostname(hostname);
        decrementRequestCount();
    });
}

void DNSResolveQueueSpiceOS::resolve(const String& hostname, uint64_t identifier, DNSCompletionHandler&& completion)
{
    ASSERT(isMainThread());
    if (m_pending.contains(identifier)) {
        completion(makeUnexpected(DNSError::Unknown));
        return;
    }

    uint64_t generation = ++m_generation;
    m_pending.emplace(identifier, PendingRequest { generation, WTF::move(completion) });
    spiceOSDNSWorker().dispatch([this, hostname = hostname.isolatedCopy(), identifier, generation] {
        auto result = resolveSpiceOSHostname(hostname);
        callOnMainThread([this, identifier, generation, result = WTF::move(result)]() mutable {
            auto pending = m_pending.find(identifier);
            if (pending == m_pending.end() || pending->second.generation != generation)
                return;
            auto completion = WTF::move(pending->second.completion);
            m_pending.erase(pending);
            completion(WTF::move(result));
        });
    });
}

void DNSResolveQueueSpiceOS::stopResolve(uint64_t identifier)
{
    ASSERT(isMainThread());
    auto pending = m_pending.find(identifier);
    if (pending == m_pending.end())
        return;
    auto completion = WTF::move(pending->second.completion);
    m_pending.erase(pending);
    completion(makeUnexpected(DNSError::Cancelled));
}

}
