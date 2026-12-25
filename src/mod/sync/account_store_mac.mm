#ifdef __APPLE__
#include "sync/account_store.h"
#import <AppKit/AppKit.h>
#import <Security/Security.h>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

namespace sync_settings {
namespace {
NSDictionary* Key(const Scope& scope){
  return @{(id)kSecClass:(id)kSecClassGenericPassword,
           (id)kSecAttrService:@"STFC Community Mod Sync",
           (id)kSecAttrAccount:[NSString stringWithUTF8String:scope.key.c_str()]};
}
std::optional<Routes> ReadKey(const Scope& scope){
  auto* query=[NSMutableDictionary dictionaryWithDictionary:Key(scope)];
  [query setObject:@YES forKey:(id)kSecReturnData];
  CFTypeRef data=nullptr;
  const auto result=SecItemCopyMatching((CFDictionaryRef)query,&data);
  if(result==errSecItemNotFound)return {};
  if(result!=errSecSuccess||!data)throw std::runtime_error("Keychain unavailable");
  struct Release{CFTypeRef data;~Release(){CFRelease(data);}} release{data};
  if(CFGetTypeID(data)!=CFDataGetTypeID())throw std::runtime_error("Invalid keychain item");
  const auto bytes=(CFDataRef)data;
  return Decode(scope,std::string(reinterpret_cast<const char*>(CFDataGetBytePtr(bytes)),CFDataGetLength(bytes)));
}
}
Routes Load(const Scope& scope){
  @autoreleasepool {
    return ReadKey(scope).value_or(Routes{});
  }
}
void Save(const Scope& scope,const Routes& expected,const Routes& desired){
  @autoreleasepool {
    auto gate=scope.path;
    gate+=".lock";
    const int fd=open(gate.c_str(),O_CREAT|O_RDWR|O_CLOEXEC|O_NOFOLLOW,0600);
    if(fd<0)throw std::runtime_error("Cannot lock settings");
    struct Guard {int fd;~Guard(){close(fd);}} guard{fd};
    if(flock(fd,LOCK_EX|LOCK_NB)!=0)throw std::runtime_error("Busy");
    const auto stored=ReadKey(scope);
    if(stored.value_or(Routes{})!=expected)throw std::runtime_error("Destinations changed");
    const auto bytes=Encode(scope,desired);
    auto* data=[NSData dataWithBytes:bytes.data() length:bytes.size()];
    auto* query=Key(scope);
    OSStatus result;
    if(stored){
      result=SecItemUpdate((CFDictionaryRef)query,(CFDictionaryRef)@{(id)kSecValueData:data});
    }else{
      auto* item=[NSMutableDictionary dictionaryWithDictionary:query];
      [item setObject:data forKey:(id)kSecValueData];
      result=SecItemAdd((CFDictionaryRef)item,nullptr);
    }
    if(result!=errSecSuccess)throw std::runtime_error("Keychain write failed");
  }
}
std::string Paste(){
  @autoreleasepool {
    NSString* value=[[NSPasteboard generalPasteboard] stringForType:NSPasteboardTypeString];
    if(!value||[value length]>4096)return {};
    const char* text=[value UTF8String];
    return text?std::string(text,[value lengthOfBytesUsingEncoding:NSUTF8StringEncoding]):std::string{};
  }
}
}
#endif
