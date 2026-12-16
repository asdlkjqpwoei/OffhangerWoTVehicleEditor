#pragma once
#include "Archive.h"
#include "DataSection.h"
#include <unordered_map>

struct Resource
{
		std::string Path, Source;
		FileSystem::path File;
		std::shared_ptr<Archive> Archive;
		ZipEntry Entry;
		int Priority{};
		std::shared_ptr<Bytes const> MemoryData;

		Bytes Read() const;
};

class ResourceIndex
{
	private:
		FileSystem::path GameRoot;
		std::string Version;
		std::string LoadedSignature;
		std::map<std::string, Resource> Files;
		std::vector<std::string> Diagnostics;

	public:
		inline std::vector<std::string> const& GetDiagnostics() const { return Diagnostics; }

		inline std::map<std::string, Resource>& GetFiles() { return Files; }

		inline std::map<std::string, Resource> const& GetFiles() const { return Files; }

		inline FileSystem::path const& GetGameRoot() const { return GameRoot; }

		inline std::string const& GetLoadedSignature() const { return LoadedSignature; }

		inline std::string const& GetVersion() const { return Version; }

		inline void SetGameRoot(FileSystem::path Path) { GameRoot = std::move(Path); }

		static std::string GameSignature(FileSystem::path const& Game);
		void Scan(FileSystem::path const& Game, std::function<void(std::string const&)> Progress = {});

		void Add(Resource Resource);
		Resource const* Find(std::string Path) const;
		std::vector<Resource const*> Suffix(std::string const& Ending) const;
};

struct Vehicle
{
		std::string Name, DisplayName, Nation, Model, Tags, ListPath, DefinitionPath, Source;
		int NationId = -1, Tier = 0;
		uint32_t Id{}, TypeCd{};
		bool Listed = false, Hidden = false, Extension = false, Enabled = true, Conflict = false;
		Bytes StockDescriptor, StockRecord;
		int Crew = 0;
		std::vector<std::string> CrewRoles;
		std::vector<uint32_t> ModuleCDs;

		static int ClassFromTags(std::string const& Tags);
		static uint32_t DecodeTypeCd(Bytes const& Descriptor);
};

class Catalog
{
	private:
		ResourceIndex Resources;
		std::vector<Vehicle> Vehicles;
		std::vector<std::string> Diagnostics;

	public:
		inline std::vector<std::string> const& GetDiagnostics() const { return Diagnostics; }

		inline ResourceIndex& GetResources() { return Resources; }

		inline ResourceIndex const& GetResources() const { return Resources; }

		inline std::vector<Vehicle>& GetVehicles() { return Vehicles; }

		inline std::vector<Vehicle> const& GetVehicles() const { return Vehicles; }

		void Rebuild(std::function<void(std::string const&)> Progress = {});
		void Scan(FileSystem::path const& Game, std::function<void(std::string const&)> Progress = {});

		Vehicle const* ByCd(uint32_t Cd) const;
		Vehicle const* ByName(std::string const& Name) const;
		Vehicle const* ModeBase(Vehicle const& Vehicle) const;
		std::vector<size_t> Search(std::string const& Query, int Origin = 0) const;
		void SortForDisplay(std::vector<size_t>& Rows,
			int Order = 0,
			std::function<int(Vehicle const&)> const& Tier = {}) const;

		std::vector<std::pair<std::string, std::string>> Documents(Vehicle const& Vehicle) const;
		DataSection LoadDefinition(Vehicle const& Vehicle) const;
		std::string Localization(std::string Key) const;
		Bytes StockDescriptor(Vehicle const& Vehicle) const;

	private:
		std::unordered_map<std::string, size_t> NameIndex;
		std::unordered_map<uint32_t, size_t> CdIndex;
		std::map<std::string, std::map<std::string, std::string>> Translations;

	protected:
		uint16_t StockComponentId(Vehicle const& V, Section const& Local, std::string const& Group) const;

		void LoadTranslations();
};
