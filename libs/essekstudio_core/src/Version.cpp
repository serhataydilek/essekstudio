#include <essekstudio/core/Version.h>

namespace essekstudio::core {

std::string_view version() noexcept
{
    return bootstrapVersion;
}

}
