#pragma once
#include "Catalog.h"
#include "Configuration.h"
#include "Defaults.h"
#include "GameDataCache.h"
#include <set>
#include <unordered_set>

using NodeAddress = std::vector<size_t>;

struct NodeName
{
		std::string Name;
		size_t Ordinal{};
};

using NamedAddress = std::vector<NodeName>;

struct VehicleDocument
{
		std::string Path;
		DataSection Initial, Loaded, Current;
		Bytes InitialBytes;
		uint32_t LoadedCrc{};
};

struct DocumentScope
{
		std::string Path, Component, Module;
		NodeAddress Root;
};

struct VehicleValue
{
		std::string Document, DisplayPath, Value, Component, Module;
		NodeAddress Address;
		bool ReadOnly{};
		std::vector<std::string> SharedVehicles;
};

struct AppliedFile
{
		bool Existed{};
		Bytes Before;
		uint32_t LastCrc{};
		uint32_t PreviousCrc{};
};

// Scalar editing never replaces a vehicle's XML schema or native mechanism.
// Applied-file preimages remain independent of the in-memory loaded baseline.
class VehicleWorkspace
{
		Catalog const* Catalogue{};
		DefaultResources const* Defaults{};
		FileSystem::path CacheFile, OverrideRoot;
		std::string ResourceSignature;
		mutable std::optional<uint32_t> CacheCrc;
		std::map<std::string, VehicleDocument> Documents;
		std::map<std::string, VehicleDocument> EditPreimages;
		std::map<std::string, AppliedFile> Applied;
		std::map<std::string, std::vector<DocumentScope>> Scopes;
		std::map<std::string, std::set<std::string>> Users;
		std::map<std::string, std::set<std::string>> Owners;
		std::unordered_set<std::string> RealParameters;
		uint64_t ChangeRevision{};
		bool InBatch{}, ResetInProgress{}, ApplyInProgress{}, LegacyLedger{};
		GameCacheResult LastCache;

	protected:
		void ApplyBatchEdits(Vehicle const& Vehicle, std::vector<VehicleValue> const& Changes);
		void ApplyDocumentReset(std::string const& Path);
		void ApplyFieldEdit(
			Vehicle const& Vehicle, std::string const& Path, NodeAddress const& Address, Section& Changed);
		void ApplyPriceCurrency(Vehicle const& Vehicle, bool Gold);
		void ApplyVehicleReset(Vehicle const& Vehicle,
			std::vector<VehicleValue> const& Fields,
			std::map<std::string, std::optional<DataSection>>& Native);

		void ApplyImportedChanges(YAML::Node const& Records, Vehicle const* Selected, size_t& Count);

		void BuildScopes();
		void IndexRealParameters(
			SectionStructure const& Node, std::string const& Prefix, size_t Skip, bool TableRoot);
		SectionStructure const& ReadScopeStructure(
			std::map<std::string, SectionStructure>& Tables, std::string const& Path);

		bool AcceptsReal(std::string const& Path, Section const& Node, NamedAddress const& Names) const;
		void CompareXmlStructure(
			std::string const& Path, NamedAddress& Names, Section const& Before, Section const& After) const;
		void ValidateStructure(
			std::string const& Path, DataSection const& Initial, DataSection const& Current) const;
		Section ValidateValue(std::string const& Path,
			Section const& Initial,
			Section const& Node,
			NamedAddress const& Names,
			std::string const& Value) const;

		void Commit(std::function<void()> const& Command);
		std::vector<std::pair<std::string, Bytes>> PendingFiles() const;
		void Persist() const;
		void RestoreCache();

	public:
		using Progress = std::function<void(std::string const&, size_t, size_t)>;

		size_t AppliedCount() const;
		VehicleDocument const& Get(std::string const& Path) const;

		inline GameCacheResult const& LastCacheRefresh() const { return LastCache; }

		// Rebind after moving a fully prepared catalogue/workspace from a worker thread.
		inline void RebindCatalog(Catalog const& Input) { Catalogue = &Input; }

		inline uint64_t Revision() const { return ChangeRevision; }

		std::vector<DocumentScope> const& VehicleScopes(Vehicle const& Vehicle) const;

		void Open(Catalog const& Input,
			DefaultResources const* NativeDefaults,
			FileSystem::path Cache,
			FileSystem::path Overrides);

		VehicleDocument& Document(std::string const& Path);

		using ValueFilter = std::function<bool(Section const&, std::string const&, DocumentScope const&)>;

		std::vector<std::string> SharedUsers(DocumentScope const& Scope) const;
		std::vector<VehicleValue> Values(Vehicle const& Vehicle, ValueFilter const& Include = {});

		static std::string Display(NamedAddress const& Names);
		static bool IsReadOnly(Section const& Node);
		static NodeAddress Locate(DataSection const& Document, NamedAddress const& Names);
		static NamedAddress Names(DataSection const& Document, NodeAddress const& Address);
		static Section& Resolve(DataSection& Document, NodeAddress const& Address);
		static Section const& Resolve(DataSection const& Document, NodeAddress const& Address);

		void Edit(Vehicle const& Vehicle,
			std::string const& Path,
			NodeAddress const& Address,
			std::string const& Value);
		void EditBatch(Vehicle const& Vehicle, std::vector<VehicleValue> const& Changes);
		bool PriceCurrency(Vehicle const& Vehicle);
		void SetPriceCurrency(Vehicle const& Vehicle, bool Gold);

		void DiscardPending();
		void ResetDocument(std::string const& Path);
		void ResetVehicle(Vehicle const& Vehicle);

		bool HasPending() const;

		size_t ModifiedVehicleCount() const;
		std::vector<std::string> PreviewSave() const;

		void ResetAll(Progress const& Report = {});
		void SaveToGame(Progress const& Report = {});

		void ExportChanges(FileSystem::path const& Target, Vehicle const* Selected = nullptr);
		size_t ImportChanges(FileSystem::path const& Source, Vehicle const* Selected = nullptr);
};
