#include <essekstudio/core/EntityId.h>

#include <iomanip>
#include <random>
#include <sstream>

namespace essekstudio::core {

EntityId makeEntityId()
{
    std::random_device device;
    std::uniform_int_distribution<std::uint64_t> distribution;
    std::ostringstream stream;
    stream << std::hex << std::setfill('0') << std::setw(16) << distribution(device)
           << std::setw(16) << distribution(device);
    return EntityId {stream.str()};
}

}
