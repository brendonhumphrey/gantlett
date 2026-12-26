// The Mac's Keychain, called directly, so the app needs no other library for it.
#include "KeychainMac.h"

#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>

namespace KeychainMac {

namespace {

// Owns one reference.
template <typename T>
class Ref
{
public:
    explicit Ref(T ref = nullptr) : m_ref(ref) {}
    ~Ref()
    {
        if (m_ref)
            CFRelease(m_ref);
    }
    Ref(const Ref &) = delete;
    Ref &operator=(const Ref &) = delete;
    T get() const { return m_ref; }
    T *out() { return &m_ref; }

private:
    T m_ref;
};

using Dictionary = Ref<CFMutableDictionaryRef>;

CFMutableDictionaryRef emptyDictionary()
{
    return CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
}

CFMutableDictionaryRef query(const QString &service, const QString &account)
{
    CFMutableDictionaryRef q = emptyDictionary();
    const Ref<CFStringRef> s(service.toCFString()), a(account.toCFString());
    CFDictionarySetValue(q, kSecClass, kSecClassGenericPassword);
    CFDictionarySetValue(q, kSecAttrService, s.get());
    CFDictionarySetValue(q, kSecAttrAccount, a.get());
    return q;
}

QString problem(OSStatus status)
{
    if (status == errSecSuccess)
        return {};
    const Ref<CFStringRef> text(SecCopyErrorMessageString(status, nullptr));
    return text.get() ? QString::fromCFString(text.get()) : QStringLiteral("Keychain error %1").arg(status);
}

} // namespace

QString read(const QString &service, const QString &account)
{
    const Dictionary q(query(service, account));
    CFDictionarySetValue(q.get(), kSecReturnData, kCFBooleanTrue);
    CFDictionarySetValue(q.get(), kSecMatchLimit, kSecMatchLimitOne);
    Ref<CFTypeRef> found;
    if (SecItemCopyMatching(q.get(), found.out()) != errSecSuccess || !found.get())
        return {};
    return QString::fromUtf8(QByteArray::fromCFData(static_cast<CFDataRef>(found.get())));
}

QString write(const QString &service, const QString &account, const QString &secret)
{
    const Dictionary q(query(service, account));
    if (secret.isEmpty()) {
        const OSStatus status = SecItemDelete(q.get());
        return status == errSecItemNotFound ? QString() : problem(status);
    }
    const Ref<CFDataRef> data(secret.toUtf8().toCFData());
    const Dictionary change(emptyDictionary());
    CFDictionarySetValue(change.get(), kSecValueData, data.get());
    OSStatus status = SecItemUpdate(q.get(), change.get());
    if (status == errSecItemNotFound) {
        CFDictionarySetValue(q.get(), kSecValueData, data.get());
        status = SecItemAdd(q.get(), nullptr);
    }
    return problem(status);
}

} // namespace KeychainMac
