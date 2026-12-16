#pragma once
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace FileSystem = std::filesystem;
using Bytes = std::vector<uint8_t>;

class BinaryData final
{
	public:
		BinaryData() = delete;

		static std::string Base64(Bytes const& Data);
		static Bytes Unbase64(std::string_view Text);

		static uint32_t Crc32(Bytes const& Data);

		static float Float32(Bytes const& Data, size_t Offset);
		static uint16_t U16(Bytes const& Data, size_t Pos);
		static uint32_t U32(Bytes const& Data, size_t Pos);
		static uint64_t U64(Bytes const& Data, size_t Pos);

		static void Append(Bytes& Data, Bytes const& Value);
		static void Append(Bytes& Data, std::string_view Value);
		static void Put16(Bytes& Data, uint16_t Value);
		static void Put32(Bytes& Data, uint32_t Value);
		static void Put64(Bytes& Data, uint64_t Value);
};

class FileIO final
{
	public:
		FileIO() = delete;

		static FileSystem::path AtomicWrite(FileSystem::path const& Path,
			Bytes const& Data,
			bool Backup = true,
			std::optional<uint32_t> ExpectedCrc = {});
		static Bytes Read(FileSystem::path const& Path, uint64_t MaxSize = 128ull * 1024 * 1024);
		static void Write(FileSystem::path const& Path, Bytes const& Bytes);
		static void WriteText(FileSystem::path const& Path, std::string const& Text);

		static FileSystem::path NativePath(FileSystem::path const& Path);
		static std::string NormalizeResourcePath(std::string Path);
		static std::string PathUtf8(FileSystem::path const& Path);
		static std::string Sha256File(FileSystem::path const& Path);
};

class GameProcess final
{
	public:
		GameProcess() = delete;

		static void EnsureWritesAllowed();
		static bool IsRunning();
};

class TextUtils final
{
	public:
		TextUtils() = delete;

		static std::string Utf8(std::wstring_view Text);
		static std::wstring Wide(std::string_view Text);

		static std::string Lower(std::string Text);
		static std::string Trim(std::string Text);

		static std::string Timestamp();
};
