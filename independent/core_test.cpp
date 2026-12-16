#include "core.hpp"
#include <stdexcept>
int main() {
 emucap::Bus bus;
 bus.rom={0x12,0x34,0x56,0x78};
 if(bus.read32(0x08000000)!=0x78563412) return 1;
 if(bus.read32(0x0a000000)!=0x78563412) return 2;
 bus.write8(0x02000001,42);
 if(bus.read8(0x02040001)!=42) return 3;
 bus.write8(0x03000001,17);
 if(bus.read8(0x03008001)!=17) return 4;
 try { bus.read8(0x04000000); return 5; } catch(const std::out_of_range&) {}
 return 0;
}
