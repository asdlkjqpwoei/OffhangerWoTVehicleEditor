#include "Configuration.h"

YAML::Node YamlFile::Read(FileSystem::path const& Path, size_t Maximum)
{
	Bytes Data = FileIO::Read(Path, Maximum);
	return YAML::Load(std::string(Data.begin(), Data.end()));
}

void YamlFile::Write(FileSystem::path const& Path, YAML::Node const& Document)
{
	std::string Text = YamlFile::Emit(Document);
	FileIO::AtomicWrite(Path, Bytes(Text.begin(), Text.end()), false);
}

std::string YamlFile::Emit(YAML::Node const& Document)
{
	YAML::Emitter Emitter;
	Emitter.SetIndent(2);
	Emitter << Document;

	if (!Emitter.good())
	{
		throw std::runtime_error("Cannot serialize YAML configuration");
	}

	return std::string(Emitter.c_str()) + "\n";
}
