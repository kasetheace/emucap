#include "core.hpp"
#include <stdexcept>
namespace emucap {
uint8_t Bus::read8(uint32_t a) const {
 switch(a >> 24) {
 case 2: return ewram[a & 0x3ffff];
 case 3: return iwram[a & 0x7fff];
 case 8: case 9: case 10: case 11: case 12: case 13: {
 auto offset = a & 0x1ffffff;
 if(offset < rom.size()) return rom[offset];
 break;
 }
 }
 throw std::out_of_range("Unimplemented bus read");
}
void Bus::write8(uint32_t a,uint8_t v) {
 switch(a >> 24) {
 case 2: ewram[a & 0x3ffff] = v; return;
 case 3: iwram[a & 0x7fff] = v; return;
 }
 throw std::out_of_range("Unimplemented bus write");
}
uint32_t Bus::read32(uint32_t a) const {
 if(a & 3) throw std::invalid_argument("Unaligned bus read");
 uint32_t v=0;
 for(unsigned i=0;i<4;++i) v |= uint32_t(read8(a+i)) << (8*i);
 return v;
}
}
