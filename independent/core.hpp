#pragma once
#include <array>
#include <cstdint>
#include <vector>
namespace emucap {
class Bus {
public:
 std::array<uint8_t, 0x40000> ewram{};
 std::array<uint8_t, 0x8000> iwram{};
 std::vector<uint8_t> rom;
 uint8_t read8(uint32_t address) const;
 void write8(uint32_t address, uint8_t value);
 uint32_t read32(uint32_t address) const;
};
struct CpuState {
 std::array<uint32_t,16> registers{};
 uint32_t cpsr = 0xD3;
};
}
