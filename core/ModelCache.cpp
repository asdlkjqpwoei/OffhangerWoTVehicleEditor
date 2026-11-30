#include "ModelCache.h"
#include "Configuration.h"

static bool IsArmorSection(Section const& Node)
{
	return Node.Name == "armor";
}

static void RemoveArmor(Section& Node)
{
	std::erase_if(Node.Children, IsArmorSection);
	for (Section& Child : Node.Children)
	{
		RemoveArmor(Child);
	}
}

static uint32_t GeometryFingerprint(DataSection Definition)
{
	RemoveArmor(Definition.GetRoot());
	Bytes Data = Definition.Serialize();

	return BinaryData::Crc32(Data);
}

static std::string SelectionKey(Vehicle const& Vehicle, AssemblySelection const& Selection)
{
	return Vehicle.Name + "|" + Selection.Chassis + "|" + std::to_string(Selection.TurretSlot) + "|" +
		   Selection.Turret + "|" + Selection.Gun + "|collision";
}

std::optional<Mesh> ModelCache::Load(FileSystem::path const& Folder, std::string const& Signature,
									 Vehicle const& Vehicle, DataSection const& Definition,
									 AssemblySelection const& Selection)
{
	FileSystem::path Path = ModelCache::Path(Folder, Vehicle, Selection);
	FileSystem::path MetadataPath = Path;
	MetadataPath.replace_extension(L"yaml");
	if (!FileSystem::is_regular_file(Path) || !FileSystem::is_regular_file(MetadataPath))
	{
		return {};
	}

	YAML::Node Metadata = YamlFile::Read(MetadataPath);
	if (Metadata["format"].as<std::string>() != "OffHanger.ArmorCache" ||
		Metadata["selection"].as<std::string>() != SelectionKey(Vehicle, Selection) ||
		Metadata["signature"].as<std::string>() != Signature ||
		Metadata["definition_crc"].as<uint32_t>() != GeometryFingerprint(Definition))
	{
		return {};
	}

	Bytes Data = FileIO::Read(Path);
	if (BinaryData::Crc32(Data) != Metadata["crc"].as<uint32_t>())
	{
		return {};
	}

	Mesh Result = MeshCodec::ReadSdk(Data);
	VehicleModel::ApplyArmorThickness(Result, Definition, Selection);

	return Result;
}

FileSystem::path ModelCache::Path(FileSystem::path const& Folder, Vehicle const& Vehicle,
								  AssemblySelection const& Selection)
{
	std::string Key = SelectionKey(Vehicle, Selection);
	return Folder /
		   TextUtils::Wide("armor-" + std::to_string(BinaryData::Crc32(Bytes(Key.begin(), Key.end()))) +
						   ".meshbin");
}

void ModelCache::Save(FileSystem::path const& Folder, std::string const& Signature, Vehicle const& Vehicle,
					  DataSection const& Definition, AssemblySelection const& Selection, Mesh const& Geometry)
{
	if (GameProcess::IsRunning())
	{
		return;
	}

	FileSystem::path Path = ModelCache::Path(Folder, Vehicle, Selection);
	Bytes Data = MeshCodec::WriteSdk(Geometry);
	YAML::Node Metadata;
	Metadata["format"] = "OffHanger.ArmorCache";
	Metadata["selection"] = SelectionKey(Vehicle, Selection);
	Metadata["signature"] = Signature;
	Metadata["definition_crc"] = GeometryFingerprint(Definition);
	Metadata["crc"] = BinaryData::Crc32(Data);
	FileIO::AtomicWrite(Path, Data, false);
	Path.replace_extension(L"yaml");
	YamlFile::Write(Path, Metadata);
}
