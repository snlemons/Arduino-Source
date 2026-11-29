/*  Agent Server: Random Hex
 *
 *  From: https://github.com/PokemonAutomation/
 *
 */

#include <stdint.h>
#include <random>
#include "Common/Cpp/Concurrency/Mutex.h"
#include "AgentServer_RandomHex.h"

namespace PokemonAutomation{
namespace AgentServer{



std::string random_hex(size_t bytes){
    static Mutex lock;
    static std::random_device device;
    std::lock_guard<Mutex> lg(lock);
    const char* digits = "0123456789abcdef";
    std::string ret;
    for (size_t c = 0; c < bytes; c++){
        uint8_t byte = (uint8_t)(device() & 0xff);
        ret += digits[byte >> 4];
        ret += digits[byte & 15];
    }
    return ret;
}



}
}
