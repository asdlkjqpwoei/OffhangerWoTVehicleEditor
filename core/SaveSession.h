#pragma once
#include "SaveGame.h"

class ParameterDefinitions;
enum class CleanupKind
{
	Invalid,
	Unavailable
};

struct SaveIssue
{
		int64_t InventoryId{};
		std::string VehicleName;
		std::string Reason;
		uint32_t TypeCd{};
		ValuePtr InventoryKey;
		std::vector<std::string> DataFields;
		std::vector<int64_t> CrewIds;
};

class SaveSession
{
		SaveGame Account;
		uint64_t ChangeRevision{};

	protected:
		void Restore(Bytes const& State);
		Bytes Snapshot() const;

	public:
		inline SaveGame& GetAccount() { return Account; }

		inline SaveGame const& GetAccount() const { return Account; }

		inline uint64_t Revision() const { return ChangeRevision; }

		void Close();
		void Open(FileSystem::path const& Path);

		// A batch is atomic, including validation failures in its final item.
		void Execute(std::string Label, std::function<void(SaveGame&)> const& Command);

		static SaveIssue DescribeDeletion(OwnedVehicle const& Vehicle, std::string Reason = {});
		static std::string InvalidVehicleReason(OwnedVehicle const& Vehicle, Catalog const& Catalogue);
		std::vector<SaveIssue> PreviewCleanup(
			Catalog const& Catalog, CleanupKind Kind, ParameterDefinitions const& Rules) const;
};
