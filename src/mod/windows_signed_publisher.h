#pragma once
#if _WIN32
#include <Windows.h>
#include <array>
#include <cstring>
#include <string_view>
#include <vector>
#include <wincrypt.h>
#include <wintrust.h>

// Call only on the primary signer selected by a successful WinVerifyTrust.
// Artifact Signing renews its leaf daily; its profile EKU survives renewal.
// https://learn.microsoft.com/azure/artifact-signing/concept-certificate-management
namespace build_identity::windows
{
inline constexpr char update_profile_eku[] = "1.3.6.1.4.1.311.97.664386437.910814316.510550690.722133748";

inline bool HasCertificateUsage(PCCERT_CONTEXT certificate, const char* oid)
{
  DWORD size = 0;
  if (!certificate || !CertGetEnhancedKeyUsage(certificate, CERT_FIND_EXT_ONLY_ENHKEY_USAGE_FLAG, nullptr, &size)
      || size < sizeof(CERT_ENHKEY_USAGE))
    return false;
  std::vector<BYTE> bytes(size);
  auto*             usage = reinterpret_cast<PCERT_ENHKEY_USAGE>(bytes.data());
  if (!CertGetEnhancedKeyUsage(certificate, CERT_FIND_EXT_ONLY_ENHKEY_USAGE_FLAG, usage, &size))
    return false;
  for (DWORD index = 0; index < usage->cUsageIdentifier; ++index)
    if (usage->rgpszUsageIdentifier[index] && std::strcmp(usage->rgpszUsageIdentifier[index], oid) == 0)
      return true;
  return false;
}

inline bool IsUpdatePublisher(const CRYPT_PROVIDER_SGNR* signer)
{
  if (!signer || signer->dwError || signer->csCertChain < 2 || !signer->pasCertChain)
    return false;
  const auto* certificate = signer->pasCertChain[0].pCert;
  const auto* root        = signer->pasCertChain[signer->csCertChain - 1].pCert;
  if (!certificate || !root)
    return false;
  // Microsoft Identity Verification Root Certificate Authority 2020, published at
  // https://www.microsoft.com/pkiops/docs/repository.htm
  constexpr std::array<BYTE, 32> expected_root{0x53, 0x67, 0xf2, 0x0c, 0x7a, 0xde, 0x0e, 0x2b, 0xca, 0x79, 0x09,
                                               0x15, 0x05, 0x6d, 0x08, 0x6b, 0x72, 0x0c, 0x33, 0xc1, 0xfa, 0x2a,
                                               0x26, 0x61, 0xac, 0xf7, 0x87, 0xe3, 0x29, 0x2e, 0x12, 0x70};
  std::array<BYTE, 32>           fingerprint{};
  DWORD                          length = static_cast<DWORD>(fingerprint.size());
  if (!CryptHashCertificate2(L"SHA256", 0, nullptr, root->pbCertEncoded, root->cbCertEncoded, fingerprint.data(),
                             &length)
      || length != fingerprint.size() || fingerprint != expected_root)
    return false;
  std::array<wchar_t, 128> publisher{};
  const auto count = CertGetNameStringW(certificate, CERT_NAME_ATTR_TYPE, 0, const_cast<char*>(szOID_COMMON_NAME),
                                        publisher.data(), static_cast<DWORD>(publisher.size()));
  return count && count <= publisher.size() && std::wstring_view(publisher.data(), count - 1) == L"Joseph Gustavson"
         && HasCertificateUsage(certificate, szOID_PKIX_KP_CODE_SIGNING)
         && HasCertificateUsage(certificate, "1.3.6.1.4.1.311.97.1.0")
         && HasCertificateUsage(certificate, update_profile_eku);
}
} // namespace build_identity::windows
#endif
