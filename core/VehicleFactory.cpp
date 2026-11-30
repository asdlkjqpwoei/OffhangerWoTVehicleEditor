#include "VehicleFactory.h"
#include <cmath>
#include <sstream>

static Section const& FirstComponent(Section const& Root, std::string const& Group)
{
	Section const* Section = Root.Child(Group);
	if (!Section || Section->Children.empty())
	{
		throw std::runtime_error("Missing stock module group: " + Group);
	}

	return Section->Children.front();
}

static ValuePtr MakeZeroList(size_t Count)
{
	ValuePtr List = Value::MakeList();
	for (size_t Index = 0; Index < Count; ++Index)
	{
		List->Items.push_back(Value::Number(0));
	}

	return List;
}

static Section MergeComponent(Section Base, Section const& Local)
{
	if (!Local.Value.empty() && TextUtils::Lower(Local.Value) != "shared")
	{
		Base.Value = Local.Value;
	}

	for (Section const& C : Local.Children)
	{
		std::vector<Section>::iterator It = std::ranges::find(Base.Children, C.Name, &Section::Name);

		if (It == Base.Children.end())
		{
			Base.Children.push_back(C);
		}
		else
		{
			*It = MergeComponent(*It, C);
		}

	}

	Base.Name = Local.Name;

	return Base;
}

StockVehicle VehicleFactory::Stock(Vehicle const& V)
{
	if (V.NationId < 0 || V.NationId > 15 || !V.TypeCd || !V.Enabled || V.Conflict)
	{
		throw std::runtime_error("Vehicle registration or nation id is unresolved");
	}

	Section const& Root = Document(V.DefinitionPath).GetRoot();
	StockVehicle Stock;
	std::string SlotPath = std::string("scripts/item_defs/vehicles/common/supply_slot_types.xml");

	if (Section const* Supply = Root.Child("supplySlots");
		Supply && SourceCatalog.GetResources().Find(SlotPath))
	{
		Section const* Slots = Document(SlotPath).GetRoot().Child("slots");
		if (!Slots)
		{
			throw std::runtime_error("Supply slot type table has no slots");
		}

		Stock.EquipmentSlots = Stock.BoosterSlots = Stock.DeviceSlots = 0;
		std::istringstream Input(Supply->Value);
		std::string Id;

		while (Input >> Id)
		{
			bool Found = false;

			for (Section const& Slot : Slots->Children)
			{
				if (Slot.Text("id") == Id)
				{
					Found = true;
					std::string Type = Slot.Text("type");
					if (Type == "optionalDevice")
					{
						++Stock.DeviceSlots;
					}

					if (Type == "equipment")
					{
						if (Section const* Meta = Slot.Child("meta"))
						{
							if (Meta->Text("equipmentType") == "regular")
							{
								++Stock.EquipmentSlots;
							}

							if (Meta->Text("equipmentType") == "battleBoosters")
							{
								++Stock.BoosterSlots;
							}

						}

					}

					break;
				}

			}

			if (!Found)
			{
				throw std::runtime_error("Unknown supply slot id: " + Id);
			}

		}

		if (Stock.EquipmentSlots > 64 || Stock.BoosterSlots > 64 || Stock.DeviceSlots > 64)
		{
			throw std::runtime_error("Vehicle supply slot count exceeds limits");
		}

	}

	if (Section const* Builtins = Root.Child("builtins");
		Builtins && !TextUtils::Trim(Builtins->Value).empty())
	{
		std::string EquipmentPath = std::string("scripts/item_defs/equipments.xml");

		if (SourceCatalog.GetResources().Find(EquipmentPath))
		{
			Section const& Equipment = Document(EquipmentPath).GetRoot();
			std::istringstream Input(Builtins->Value);
			std::string Name;
			std::vector<std::pair<int, uint32_t>> Required;

			while (Input >> Name)
			{
				if (Section const* Definition = Equipment.Child(Name))
				{
					std::string Id = Definition->Text("id");
					int Priority = INT_MAX;
					std::istringstream Tags(Definition->Text("tags"));
					std::string Tag;
					while (Tags >> Tag)
					{
						if (Tag.starts_with("builtin_priority_"))
						{
							Priority = std::stoi(Tag.substr(17));
						}

					}
					if (!Id.empty())
					{
						Required.emplace_back(Priority, (uint32_t(std::stoul(Id)) << 8) | 11);
					}

				}
				else
				{
					throw std::runtime_error("Required built-in equipment is absent: " + Name);
				}

			}

			std::sort(Required.begin(), Required.end());
			for (const std::pair<int, unsigned int>& Pair : Required)
			{
				unsigned const int& Cd = Pair.second;

				Stock.BuiltinEquipment.push_back(Cd);
			}

		}
		else
		{
			throw std::runtime_error("Missing equipment definitions for this vehicle's built-in equipment");
		}

	}

	Section const* Crew = Root.Child("crew");
	if (Crew)
	{
		for (Section const& Role : Crew->Children)
		{
			Stock.Roles.push_back(Role.Name);
		}

	}

	Bytes Components;

	AppendStockComponent(V, Components, Stock, FirstComponent(Root, "chassis"), "chassis", 2);
	AppendStockComponent(V, Components, Stock, FirstComponent(Root, "engines"), "engines", 5);
	AppendStockComponent(V, Components, Stock, FirstComponent(Root, "fuelTanks"), "fuelTanks", 6);
	AppendStockComponent(V, Components, Stock, FirstComponent(Root, "radios"), "radios", 7);

	for (int Slot = 0;; ++Slot)
	{
		Section const* TurretGroup = Root.Child("turrets" + std::to_string(Slot));
		if (!TurretGroup)
		{
			break;
		}

		if (TurretGroup->Children.empty())
		{
			throw std::runtime_error("Empty stock turret group");
		}

		Section const& Turret = TurretGroup->Children.front();
		uint32_t Tcd = AppendStockComponent(V, Components, Stock, Turret, "turrets", 3);
		Section const* Guns = Turret.Child("guns");
		if (!Guns || Guns->Children.empty())
		{
			throw std::runtime_error("Stock turret has no gun");
		}

		Section const& GunLocal = Guns->Children.front();
		uint32_t Gcd = AppendStockComponent(V, Components, Stock, GunLocal, "guns", 4);
		Stock.TurretGunCDs.emplace_back(Tcd, Gcd);

		if (Slot == 0)
		{
			Section Gun = EffectiveComponent(V, "guns", GunLocal);
			int Capacity = std::stoi(Gun.Text("maxAmmo", "0"));
			Section* Shots = Gun.Child("shots");

			if (Shots && !Shots->Children.empty())
			{
				std::vector<double> Portions;

				for (Section const& Shot : Shots->Children)
				{
					std::string ShellName = TextUtils::Trim(Shot.Text("shell", Shot.Name));
					Section Shell;
					Shell.Name = ShellName;
					uint16_t Id = ComponentId(V, "shells", Shell);
					Stock.Ammunition.emplace_back((uint32_t(Id) << 8) | (uint32_t(V.NationId) << 4) | 10, 0);
					Portions.push_back(std::stod(Shot.Text("defaultPortion", "1")));
				}

				int ClipSize = 1;
				if (Section* Clip = Gun.Child("clip"))
				{
					ClipSize = std::max(1, std::stoi(Clip->Text("count", "1")));
				}

				if (ClipSize == Capacity)
				{
					ClipSize = 1;
				}

				if (Capacity < 0 || Capacity > 100000)
				{
					throw std::runtime_error("Invalid ammunition capacity");
				}

				int Remaining = Capacity;

				for (size_t I = 0; I < Portions.size(); ++I)
				{
					if (!std::isfinite(Portions[I]) || Portions[I] < 0 || Portions[I] > 100)
					{
						throw std::runtime_error("Invalid default ammunition portion");
					}

					int Count = int(std::floor(Portions[I] * Capacity / ClipSize + .5)) * ClipSize;
					Count = std::clamp(Count, 0, Remaining);
					Stock.Ammunition[I].second = Count;
					Remaining -= Count;
				}

			}

		}

	}

	if (Stock.TurretGunCDs.empty())
	{
		throw std::runtime_error("Vehicle has no supported turret/gun slot");
	}

	uint8_t Header = uint8_t((V.NationId << 4) | 1 | (V.Id > 255 ? 2 : 0));
	Stock.Descriptor = {Header, uint8_t(V.Id)};
	if (V.Id > 255)
	{
		Stock.Descriptor.push_back(uint8_t(V.Id >> 8));
	}

	BinaryData::Append(Stock.Descriptor, Components);
	Stock.Descriptor.push_back(0);

	return Stock;
}

uint32_t VehicleFactory::AppendStockComponent(Vehicle const& V, Bytes& Components, StockVehicle& Stock,
											  Section const& Local, std::string const& Group, int Type)
{
	uint16_t Id = ComponentId(V, Group, Local);
	BinaryData::Put16(Components, Id);
	uint32_t Cd = (uint32_t(Id) << 8) | (uint32_t(V.NationId) << 4) | Type;
	Stock.ModuleCDs.push_back(Cd);
	return Cd;
}

uint16_t VehicleFactory::ComponentId(Vehicle const& V, std::string const& Group, Section const& Local)
{
	std::string Id = Local.Text("id");

	if (Id.empty())
	{
		for (Section const* Table : ComponentTables(V, Group))
		{
			Section const* Ids = Table->Child("ids");
			if (Ids)
			{
				if (Section const* Item = Ids->Child(Local.Name))
				{
					Id = Item->Value;
				}

			}

			if (Id.empty())
			{
				if (Section const* Item = Table->Child(Local.Name))
				{
					Id = Item->Text("id");
				}

			}

			if (!Id.empty())
			{
				break;
			}

		}

	}

	if (Id.empty())
	{
		throw std::runtime_error("No declared module id: " + Group + "/" + Local.Name);
	}

	unsigned long N = std::stoul(Id);
	if (N > 65535)
	{
		throw std::runtime_error("Module id exceeds supported range");
	}

	bool Body = !Local.Children.empty();

	for (Section const* Table : ComponentTables(V, Group))
	{
		if (Section const* Item = Table->Child(Local.Name))
		{
			Body |= !Item->Children.empty();
		}

		if (Section const* Shared = Table->Child("shared"))
		{
			if (Section const* Item = Shared->Child(Local.Name))
			{
				Body |= !Item->Children.empty();
			}

		}

	}

	if (!Body)
	{
		throw std::runtime_error("Module has an id but no usable definition: " + Local.Name);
	}

	return uint16_t(N);
}

std::vector<Section const*> VehicleFactory::ComponentTables(Vehicle const& V, std::string const& Group)
{
	unsigned long long Marker = V.DefinitionPath.find("scripts/item_defs/vehicles/");
	std::string Prefix = Marker == V.DefinitionPath.npos ? "" : V.DefinitionPath.substr(0, Marker);
	std::vector<Section const*> Result;
	std::vector<std::string> Paths;
	if (!Prefix.empty())
	{
		Paths.push_back(Prefix + "scripts/item_defs/vehicles/" + V.Nation + "/components/" + Group + ".xml");
	}

	Paths.push_back("scripts/item_defs/vehicles/" + V.Nation + "/components/" + Group + ".xml");
	for (std::string const& Path : Paths)
	{
		if (SourceCatalog.GetResources().Find(Path))
		{
			Result.push_back(&Document(Path).GetRoot());
		}

	}

	return Result;
}

DataSection const& VehicleFactory::Document(std::string const& Path)
{
	std::string Key = TextUtils::Lower(Path);
	decltype(Tables)::iterator It = Tables.find(Key);
	if (It != Tables.end())
	{
		return It->second;
	}

	Resource const* R = SourceCatalog.GetResources().Find(Path);
	if (!R)
	{
		throw std::runtime_error("Missing definition: " + Path);
	}

	return Tables.emplace(Key, DataSection::Parse(R->Read())).first->second;
}

Section VehicleFactory::EffectiveComponent(Vehicle const& V, std::string const& Group, Section const& Local)
{
	Section Result;
	Result.Name = Local.Name;
	std::vector<Section const*> Sources = ComponentTables(V, Group);

	for (decltype(Sources)::reverse_iterator It = Sources.rbegin(); It != Sources.rend(); ++It)
	{
		if (Section const* Node = (*It)->Child(Local.Name))
		{
			Result = MergeComponent(std::move(Result), *Node);
		}

		if (Section const* Shared = (*It)->Child("shared"))
		{
			if (Section const* Node = Shared->Child(Local.Name))
			{
				Result = MergeComponent(std::move(Result), *Node);
			}

		}

	}

	return MergeComponent(std::move(Result), Local);
}

ValuePtr StockVehicle::Record() const
{
	ValuePtr Result = Value::Make(ValueKind::Dictionary);
	Result->Set("compDescr", Value::FromBytes(Descriptor));
	Result->Set("crew", Value::MakeList(Roles.size()));
	ValuePtr Shells = Value::MakeList();

	for (std::pair<unsigned int, int> Pair : Ammunition)
	{
		unsigned int& ShellCd = Pair.first;
		int& ShellCount = Pair.second;

		Shells->Items.push_back(Value::Number(ShellCd));
		Shells->Items.push_back(Value::Number(ShellCount));
	}

	Result->Set("shells", Shells);

	ValuePtr Equipment = MakeZeroList(EquipmentSlots);
	if (BuiltinEquipment.size() > EquipmentSlots)
	{
		throw std::runtime_error("Built-in equipment exceeds available supply slots");
	}

	for (size_t Index = 0; Index < BuiltinEquipment.size(); ++Index)
	{
		Equipment->Items[Index] = Value::Number(BuiltinEquipment[Index]);
	}

	Result->Set("eqs", Equipment);
	ValuePtr Eqs = Value::MakeList();
	Eqs->Items.push_back(Pickle::Read(Pickle::Write(Equipment)));
	Result->Set("eqsLayout", Eqs);
	Result->Set("boosters", MakeZeroList(BoosterSlots));
	ValuePtr Boost = Value::MakeList();
	Boost->Items.push_back(MakeZeroList(BoosterSlots));
	Result->Set("boostersLayout", Boost);
	ValuePtr Devices = Value::MakeList();
	Devices->Items.push_back(MakeZeroList(DeviceSlots));
	Result->Set("devicesLayout", Devices);
	ValuePtr Layouts = Value::Make(ValueKind::Dictionary);

	if (!TurretGunCDs.empty())
	{
		ValuePtr Key = Value::Make(ValueKind::Tuple);
		Key->Items = {Value::Number(TurretGunCDs[0].first), Value::Number(TurretGunCDs[0].second)};
		ValuePtr Array = Value::MakeList();
		Array->Items.push_back(Pickle::Read(Pickle::Write(Shells)));
		Array->Items.push_back(Pickle::Read(Pickle::Write(Shells)));
		Layouts->Pairs.emplace_back(Key, Array);
		Result->Set("_shellsLayoutKey", Key);
	}

	Result->Set("shellsLayout", Layouts);
	Result->Set("settings", Value::Number(0));
	ValuePtr Indexes = Value::Make(ValueKind::Dictionary);
	Indexes->Set(1, Value::Number(0));
	Indexes->Set(2, Value::Number(0));
	Result->Set("layoutIndexes", Indexes);

	return Result;
}
