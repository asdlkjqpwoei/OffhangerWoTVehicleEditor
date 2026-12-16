#pragma once
#include "Geometry.h"

// Cached meshes contain assembled geometry. Armor values always come from the
// current working XML so editing a thickness never requires rebuilding geometry.
class ModelCache final
{
	public:
		ModelCache() = delete;

		static std::optional<Mesh> Load(FileSystem::path const& Folder,
			std::string const& Signature,
			Vehicle const& Vehicle,
			DataSection const& Definition,
			AssemblySelection const& Selection);
		static FileSystem::path Path(
			FileSystem::path const& Folder, Vehicle const& Vehicle, AssemblySelection const& Selection);
		static void Save(FileSystem::path const& Folder,
			std::string const& Signature,
			Vehicle const& Vehicle,
			DataSection const& Definition,
			AssemblySelection const& Selection,
			Mesh const& Mesh);
};
