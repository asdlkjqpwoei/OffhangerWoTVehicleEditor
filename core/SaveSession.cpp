#include "SaveSession.h"
#include "Crew.h"
#include "Json.h"
#include "VehicleParameters.h"
#include <set>

void SaveSession::Close()
{
	Account = {};
	++ChangeRevision;
}

void SaveSession::Open(FileSystem::path const& Path)
{
	SaveGame Loaded;
	Loaded.Open(Path);
	Account = std::move(Loaded);
	++ChangeRevision;
}

void SaveSession::Execute(std::string /*Label*/, std::function<void(SaveGame&)> const& Command)
{
	GameProcess::EnsureWritesAllowed();
	if (!Account.GetRoot())
	{
		throw std::runtime_error("Open an account save first");
	}

	Bytes Before = Snapshot();
	bool WasDirty = Account.IsDirty();

	try
	{
		Command(Account);
		if (Snapshot() == Before)
		{
			return;
		}

		Account.SetDirty(true);
		++ChangeRevision;
	}
	catch (...)
	{
		Restore(Before);
		Account.SetDirty(WasDirty);
		++ChangeRevision;
		throw;
	}
}

SaveIssue SaveSession::DescribeDeletion(OwnedVehicle const& Owned, std::string Reason)
{
	SaveIssue Issue{Owned.InventoryId, Owned.Known ? Owned.Display + " · " + Owned.Name : Owned.Name,
					std::move(Reason), Owned.TypeCd, Owned.InventoryKey};

	if (Owned.Record && Owned.Record->Kind == ValueKind::Dictionary)
	{
		for (const std::pair<ValuePtr, ValuePtr>& Pair : Owned.Record->Pairs)
		{
			const ValuePtr& Key = Pair.first;
			const ValuePtr& Value = Pair.second;

			std::string Preview = Value ? Value->Display() : "None";
			if (Preview.size() > 240)
			{
				Preview = "text (" + std::to_string(Preview.size()) + " bytes)";
			}

			Issue.DataFields.push_back(Key->Display() + " = " + Preview);
		}

	}
	else
	{
		Issue.DataFields.push_back(Owned.Record ? Owned.Record->Display() : "None");
	}

	if (ValuePtr Crew = Owned.Record ? Owned.Record->Get("crew") : nullptr)
	{
		for (const std::shared_ptr<Value>& Member : Crew->Items)
		{
			if (Member && Member->Kind != ValueKind::None)
			{
				Issue.CrewIds.push_back(Member->AsInt(-1));
			}

		}

	}

	return Issue;
}

std::string SaveSession::InvalidVehicleReason(OwnedVehicle const& Owned, Catalog const& Catalogue)
{
	if (Owned.InventoryId < 1)
	{
		return "invalid_inventory_key";
	}

	if (!Owned.TypeCd)
	{
		return "invalid_descriptor";
	}

	Vehicle const* Definition = Catalogue.ByCd(Owned.TypeCd);
	if (!Definition)
	{
		return "missing_vehicle";
	}

	if (!Definition->Listed || !Definition->Enabled || Definition->Conflict)
	{
		return "missing_registration";
	}

	if (!Catalogue.GetResources().Find(Definition->DefinitionPath) && Definition->StockDescriptor.empty())
	{
		return "missing_definition";
	}

	return {};
}

std::vector<SaveIssue> SaveSession::PreviewCleanup(Catalog const& Catalog, CleanupKind Kind,
												   ParameterDefinitions const& Rules) const
{
	std::vector<SaveIssue> Result;
	std::map<std::string, DataSection> Metadata;

	for (OwnedVehicle const& Owned : Account.Inventory(Catalog))
	{
		Vehicle const* Definition = Catalog.ByCd(Owned.TypeCd);
		std::string Invalid = InvalidVehicleReason(Owned, Catalog);
		std::string Reason = Kind == CleanupKind::Invalid ? Invalid : "";

		if (Kind == CleanupKind::Unavailable && Invalid.empty() && Definition)
		{
			Section const* Entry = nullptr;

			if (Resource const* Resource = Catalog.GetResources().Find(Definition->ListPath))
			{
				if (!Metadata.contains(Definition->ListPath))
				{
					Metadata.emplace(Definition->ListPath, DataSection::Parse(Resource->Read()));
				}

				Entry = Metadata.at(Definition->ListPath).GetRoot().Child(Definition->Model);
			}

			if (Rules.Classify(*Definition, Entry, &Catalog).HiddenByDefault)
			{
				Reason = "unavailable";
			}

		}

		if (!Reason.empty())
		{
			Result.push_back(DescribeDeletion(Owned, Reason));
		}

	}

	return Result;
}

void SaveSession::Restore(Bytes const& State)
{
	Account.SetRoot(Account.IsLegacyJson() ? SaveJson::Read(State) : Pickle::Read(State));
	Account.SetDirty(true);
}

Bytes SaveSession::Snapshot() const
{
	return Account.IsLegacyJson() ? SaveJson::Write(Account.GetRoot()) : Pickle::Write(Account.GetRoot());
}
