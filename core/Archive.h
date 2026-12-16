#pragma once
#include "Common.h"

struct ZipEntry
{
		std::string Name;
		uint16_t Method{}, Flags{};
		uint32_t Crc{};
		uint64_t Size{}, Compressed{}, Offset{};
};

class Archive
{
		FileSystem::path SourcePath;

		std::vector<ZipEntry> Entries;

	public:
		inline std::vector<ZipEntry> const& GetEntries() const { return Entries; }

		inline FileSystem::path const& GetPath() const { return SourcePath; }

		explicit Archive(FileSystem::path Path, std::function<bool(std::string const&)> Filter = {});

		Bytes Read(ZipEntry const& Entry) const;

		static void WriteZip(
			FileSystem::path const& Path, std::vector<std::pair<std::string, Bytes>> const& Files);
};
