#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace game {

struct ProgramLoadResult {
    bool ok = false;
    std::vector<uint8_t> bytes;
    std::string error;
};

ProgramLoadResult load_binary_program(const std::string& path) noexcept;

ProgramLoadResult assemble_asm_to_binary(
    const std::filesystem::path& asm_path,
    const std::filesystem::path& out_bin_path,
    const std::string& assembler
) noexcept;

bool write_program_to_memory(
    std::array<uint8_t, 65536>& memory,
    const std::vector<uint8_t>& program,
    uint16_t load_addr
) noexcept;

} // namespace game
