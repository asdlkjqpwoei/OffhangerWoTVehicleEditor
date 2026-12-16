#pragma once
#include "Crew.h"

struct OwnedCrew
{
		ValuePtr Key, LegacyVehicleKey;
		int64_t Id{}, VehicleId{};
		uint32_t TrainingCd{};
		CrewInfo Info;
		bool Valid{};
		int Class{};
		std::string Name, Theme, ThemeLabel, VehicleName, MountedVehicle, RecruitKey;
};

struct RecruitVariant
{
		int Nation{};
		Passport Passport;
		bool Female{}, Premium{};
		std::vector<int> Roles;
		std::vector<std::string> Vehicles;
};

struct RecruitCandidate
{
		std::string Key, Name, Theme, ThemeLabel;
		std::vector<RecruitVariant> Variants;
		bool Repeatable{};

		bool Allows(int Nation = -1, int Role = 0) const;
		bool AllowsVehicle(Vehicle const& Vehicle) const;
};

class Barracks final
{
	public:
		Barracks() = delete;

		static std::vector<RecruitCandidate> Candidates(CrewCatalog const& Names);
		static std::vector<OwnedCrew> Roster(
			SaveGame const& Save, Catalog const& Vehicles, CrewCatalog const& Names);
		static std::vector<int> VehicleRoles(Catalog const& Vehicles, Vehicle const& Vehicle);

		static void Dismiss(SaveGame& Save, OwnedCrew const& Crew, bool FromAccount);
		static int64_t Recruit(SaveGame& Save,
			Catalog const& Vehicles,
			CrewCatalog const& Names,
			RecruitCandidate const& Candidate,
			int Nation,
			int Class,
			uint32_t VehicleCd,
			int Role);
		static void SetExperience(SaveGame& Save, OwnedCrew const& Crew, uint32_t Experience);
};
