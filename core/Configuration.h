#pragma once
#include "Common.h"
#include "yaml-cpp/yaml.h"

class YamlFile final
{
	public:
		YamlFile() = delete;

		static YAML::Node Read(FileSystem::path const& Path, size_t Maximum = 4 * 1024 * 1024);
		static void Write(FileSystem::path const& Path, YAML::Node const& Document);

		static std::string Emit(YAML::Node const& Document);
};
