#pragma once

#include <WebCore/CertificateSummary.h>
#include <optional>

namespace WebCore {

// Local and synthetic responses carry no peer certificate.
class CertificateInfo {
public:
    bool isEmpty() const { return true; }
    CertificateInfo isolatedCopy() const { return { }; }
    std::optional<CertificateSummary> summary() const { return std::nullopt; }

    friend bool operator==(const CertificateInfo&, const CertificateInfo&) = default;
};

} // namespace WebCore
