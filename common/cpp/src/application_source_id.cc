#include "application_windows.h"

#include <cstdlib>
#include <cstring>

namespace flutter_webrtc_plugin {

unsigned ApplicationPidFromSourceId(const std::string& source_id) {
  const size_t prefix = std::strlen(kApplicationSourcePrefix);
  if (source_id.compare(0, prefix, kApplicationSourcePrefix) != 0 ||
      source_id.size() == prefix) {
    return 0;
  }
  char* end = nullptr;
  const unsigned long pid = std::strtoul(source_id.c_str() + prefix, &end, 10);
  return *end == '\0' ? static_cast<unsigned>(pid) : 0;
}

}  // namespace flutter_webrtc_plugin
