#pragma once
#include "Catalog.h"
#include "Pickle.h"
class CrewCatalog;
class VehicleFactory;

struct OwnedVehicle
{
		int64_t InventoryId{};
		uint32_t TypeCd{};
		std::string Name, Display;
		int Tier{};
		bool Known{};
		ValuePtr Record;
		ValuePtr InventoryKey;
};

class SaveGame
{
	private:
		FileSystem::path Path;
		ValuePtr Root;
		uint32_t OriginalCrc{};
		bool Dirty = false;
		bool Json922 = false;

	public:
		inline FileSystem::path const& GetPath() const { return Path; }

		inline ValuePtr const& GetRoot() const { return Root; }

		inline bool IsDirty() const { return Dirty; }

		inline bool IsLegacyJson() const { return Json922; }

		inline void SetDirty(bool Value) { Dirty = Value; }

		inline void SetLegacyJson(bool Value) { Json922 = Value; }

		inline void SetRoot(ValuePtr Value) { Root = std::move(Value); }

		void Open(FileSystem::path const& Path);
		FileSystem::path Save(FileSystem::path const& Target);

		int64_t Currency(std::string const& Key) const;
		void SetCurrency(std::string const& Key, int64_t Value);
		void SetVehicleXp(uint32_t TypeCd, int64_t Xp);
		int64_t VehicleXp(uint32_t TypeCd) const;

		void EditProperty(std::vector<size_t> const& Address, std::string const& Input);
		std::vector<SaveProperty> Properties(std::string const& Search = {});

		int64_t AddVehicle(Vehicle const& Vehicle,
			Catalog const& Catalog,
			bool WithCrew = true,
			CrewCatalog const* CrewNames = nullptr,
			VehicleFactory* Factory = nullptr);
		int64_t CloneVehicle(int64_t InventoryId, bool CloneCrew = true);
		size_t DeduplicateVehicles(Catalog const& Catalog);
		std::vector<OwnedVehicle> Inventory(Catalog const& Catalog) const;
		void RemoveVehicle(int64_t InventoryId);
		void RemoveVehicleEntry(ValuePtr const& InventoryKey);
};
