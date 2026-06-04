#include "game/program_loader.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <system_error>

namespace game {

namespace {

int run_command(const std::string& command) noexcept {
    return std::system(command.c_str());
}

std::string q(const std::filesystem::path& p) {
    return "\"" + p.string() + "\"";
}

} // namespace

ProgramLoadResult load_binary_program(const std::string& path) noexcept {
    ProgramLoadResult result{};
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        result.error = "could not open file: " + path;
        return result;
    }

    result.bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    if (result.bytes.empty()) {
        result.error = "binary file is empty: " + path;
        return result;
    }
    if (result.bytes.size() > 65536) {
        result.error = "binary is larger than 64KB memory: " + path;
        return result;
    }

    result.ok = true;
    return result;
}

ProgramLoadResult assemble_asm_to_binary(
    const std::filesystem::path& asm_path,
    const std::filesystem::path& out_bin_path,
    const std::string& assembler
) noexcept {
    ProgramLoadResult result{};
    if (assembler.empty()) {
        result.error = "assembler executable is empty";
        return result;
    }
    if (!std::filesystem::exists(asm_path)) {
        result.error = "asm file not found: " + asm_path.string();
        return result;
    }

    std::error_code ec;
    std::filesystem::create_directories(out_bin_path.parent_path(), ec);
    if (ec) {
        result.error = "failed to create output directory: " + out_bin_path.parent_path().string();
        return result;
    }

    // For 64tass we require flat binary output. This avoids generating
    // object/output formats that don't map directly to robot memory bytes.
    const std::string cmd1 = assembler + " --flat -o " + q(out_bin_path) + " " + q(asm_path);
    int rc = run_command(cmd1);
    if (rc != 0 && assembler.find("64tass") == std::string::npos) {
        const std::string cmd2 = assembler + " -o " + q(out_bin_path) + " " + q(asm_path);
        rc = run_command(cmd2);
    }
    if (rc != 0) {
        result.error = "assembler failed (" + assembler + "), exit code " + std::to_string(rc);
        return result;
    }

    return load_binary_program(out_bin_path.string());
}

bool write_program_to_memory(
    std::array<uint8_t, 65536>& memory,
    const std::vector<uint8_t>& program,
    uint16_t load_addr
) noexcept {
    const size_t start = static_cast<size_t>(load_addr);
    if (start >= memory.size()) {
        return false;
    }

    const size_t available = memory.size() - start;
    if (program.size() > available) {
        return false;
    }

    std::copy(program.begin(), program.end(), memory.begin() + static_cast<std::ptrdiff_t>(start));
    return true;
}

} // namespace game
