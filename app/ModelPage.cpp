#include "EditorWindow.h"
#include "ModelCache.h"
#include <sstream>

using Controls::Grid;
using Controls::ListView;
using Controls::ListViewItem;
using Controls::TextBox;
using winrt::box_value;
using winrt::fire_and_forget;
using winrt::get_abi;
using winrt::resume_background;

static Section const* FirstChild(Section const* Group)
{
	return Group && !Group->Children.empty() ? &Group->Children.front() : nullptr;
}

static std::string ThicknessText(float Thickness)
{
	std::ostringstream Text;
	Text << Thickness;
	return Text.str();
}

bool EditorWindow::ArmorVisible() const
{
	return CurrentPage == 0 && CurrentVehicleTab == 2 && ActiveVehicle < GameCatalog.GetVehicles().size();
}

Grid EditorWindow::BuildModelPanel()
{
	Controls::Grid Page = UiLayout::Rows({UiLayout::Auto(), UiLayout::Star()});
	ArmorInfo = UiLayout::Label(Tr("Armor.Loading"), 12);
	Page.Children().Append(ArmorInfo);
	Controls::Grid Body = UiLayout::Columns({UiLayout::Star(), UiLayout::Pixels(300)});
	Grid::SetRow(Body, 1);
	Page.Children().Append(Body);
	ModelView = ModelViewport::Create();
	Body.Children().Append(ModelView->Element());
	ModelView->SetOnError(std::bind_front(&EditorWindow::OnModelError, this));
	Controls::Grid Inspector = UiLayout::Rows({UiLayout::Auto(), UiLayout::Star(), UiLayout::Auto()});
	Grid::SetColumn(Inspector, 1);
	Body.Children().Append(Inspector);
	Inspector.Children().Append(UiLayout::Label(Tr("Armor.Zones"), 18));
	ArmorMaterials = ListView();
	Grid::SetRow(ArmorMaterials, 1);
	Inspector.Children().Append(ArmorMaterials);
	ArmorThickness = TextBox();
	ArmorThickness.Header(box_value(Tr("Armor.Thickness")));
	ArmorThickness.IsReadOnly(true);
	Grid::SetRow(ArmorThickness, 2);
	Inspector.Children().Append(ArmorThickness);
	Grid::SetRow(Inspector, 0);
	std::shared_ptr<unsigned int> EditingMaterial = std::make_shared<uint32_t>(UINT32_MAX);

	ArmorMaterials.SelectionChanged(
		std::bind(&EditorWindow::OnArmorMaterialSelected, this, EditingMaterial, std::placeholders::_1));

	ModelView->SetOnPicked(std::bind_front(&EditorWindow::OnArmorMaterialPicked, this, EditingMaterial));

	BindDeferredEdit(ArmorThickness,
					 std::bind_front(&EditorWindow::CommitArmorThickness, this, EditingMaterial));

	return Page;
}

bool EditorWindow::CommitArmorThickness(std::shared_ptr<uint32_t> const& EditingMaterial,
										Controls::TextBox const& Input)
{
	if (Input != ArmorThickness || !ArmorVisible() || !ActiveMesh)
	{
		return true;
	}

	try
	{
		UpdateArmorThickness(*EditingMaterial);
		return true;
	}
	catch (std::exception const& Error)
	{
		SetStatus(UiText::HString(Error.what()));
		return false;
	}
}

void EditorWindow::DeactivateArmor()
{
	++ArmorGeneration;
	if (ModelView)
	{
		ModelView->SetActive(false);
	}

	ModelView.reset();
	ActiveMesh.reset();
	ArmorFields.clear();
	LoadedVehicle.clear();
	if (ArmorItem)
	{
		ArmorItem.Content(nullptr);
	}
}

fire_and_forget EditorWindow::LoadModel()
{
	try
	{
		std::shared_ptr<EditorWindow> Lifetime = shared_from_this();
		if (!ArmorVisible() || !ModelView)
		{
			co_return;
		}

		uint64_t Generation = ++ArmorGeneration;
		Vehicle Vehicle = GameCatalog.GetVehicles().at(ActiveVehicle);
		DataSection Definition = VehicleData.Document(Vehicle.DefinitionPath).Current;
		std::shared_ptr<Catalog> Snapshot = std::make_shared<Catalog>(GameCatalog);
		FileSystem::path CacheFolder = Preferences.CacheFolder / L"Models";
		AssemblySelection Selection;
		Selection.Collision = true;
		winrt::apartment_context UiThread;
		std::shared_ptr<Mesh> Loaded;
		std::exception_ptr Failure;
		co_await resume_background();

		try
		{
			std::optional<Mesh> Cached = ModelCache::Load(
				CacheFolder, Snapshot->GetResources().GetLoadedSignature(), Vehicle, Definition, Selection);

			if (Cached)
			{
				Loaded = std::make_shared<Mesh>(std::move(*Cached));
			}
			else
			{
				Loaded =
					std::make_shared<Mesh>(VehicleModel::Build(*Snapshot, Vehicle, Definition, Selection));

				try
				{
					ModelCache::Save(CacheFolder, Snapshot->GetResources().GetLoadedSignature(), Vehicle,
									 Definition, Selection, *Loaded);
				}
				catch (...)
				{
					if (!GameProcess::IsRunning())
					{
						throw;
					}

				}
			}

		}
		catch (...)
		{
			Failure = std::current_exception();
		}

		co_await UiThread;
		if (Generation != ArmorGeneration || !ArmorVisible() || !ModelView ||
			GameCatalog.GetVehicles()[ActiveVehicle].Name != Vehicle.Name)
		{
			co_return;
		}

		if (Failure)
		{
			try
			{
				std::rethrow_exception(Failure);
			}
			catch (std::exception const& Error)
			{
				ArmorInfo.Text(UiText::HString(Error.what()));
				Log(Error.what());
			}

			co_return;
		}

		ActiveMesh = std::move(Loaded);
		LoadedVehicle = Vehicle.Name;
		std::vector<VehicleValue> Values = VehicleData.Values(Vehicle);
		Section const& Root = Definition.GetRoot();
		Section const* Chassis = FirstChild(Root.Child("chassis"));
		Section const* Turret = FirstChild(Root.Child("turrets0"));
		Section const* Gun = Turret ? FirstChild(Turret->Child("guns")) : nullptr;

		for (uint32_t Index = 0; Index < ActiveMesh->Materials.size(); ++Index)
		{
			MeshMaterial const& Material = ActiveMesh->Materials[Index];
			if (!Material.Zone.starts_with("armor_"))
			{
				continue;
			}

			std::string Prefix, Group, Module;
			if (Material.Component == "Hull")
			{
				Prefix = "/hull";
			}

			if (Material.Component == "Chassis" && Chassis)
			{
				Prefix = "/chassis/" + Chassis->Name;
				Group = "chassis";
				Module = Chassis->Name;
			}

			if (Material.Component == "Turret" && Turret)
			{
				Prefix = "/turrets0/" + Turret->Name;
				Group = "turrets";
				Module = Turret->Name;
			}

			if (Material.Component == "Gun" && Turret && Gun)
			{
				Prefix = "/turrets0/" + Turret->Name + "/guns/" + Gun->Name;
				Group = "guns";
				Module = Gun->Name;
			}

			std::string Suffix = "/armor/" + Material.Zone;

			for (VehicleValue const& Field : Values)
			{
				if ((Field.Document == Vehicle.DefinitionPath && Field.DisplayPath == Prefix + Suffix) ||
					(!Group.empty() && Field.Component == Group && Field.Module == Module &&
					 Field.DisplayPath.ends_with(Suffix)))
				{
					ArmorFields[Index] = Field;
					break;
				}

			}

		}

		RefreshModelArmor();
		ModelView->SetMesh(ActiveMesh);
		std::string Summary =
			std::to_string(ActiveMesh->Triangles.size()) + " " + UiText::String(Tr("Armor.Triangles"));
		for (std::string const& Diagnostic : ActiveMesh->Diagnostics)
		{
			Summary += "\n" + Diagnostic;
		}

		ArmorInfo.Text(UiText::HString(Summary));
	}
	catch (...)
	{
		co_return;
	}
}

void EditorWindow::OnArmorMaterialPicked(std::shared_ptr<uint32_t> const& EditingMaterial, uint32_t Material)
{
	if (Material == UINT32_MAX)
	{
		return;
	}

	ArmorMaterials.SelectedIndex(int(Material));
	SelectArmorMaterial(EditingMaterial, int(Material));
}

void EditorWindow::OnArmorMaterialSelected(std::shared_ptr<uint32_t> const& EditingMaterial,
										   IInspectable const& Sender)
{
	SelectArmorMaterial(EditingMaterial, Sender.as<ListView>().SelectedIndex());
}

void EditorWindow::OnModelError(std::string const& Error)
{
	SetStatus(UiText::HString(Error));
}

void EditorWindow::RefreshModelArmor()
{
	if (!ActiveMesh || !ArmorMaterials || !ArmorVisible())
	{
		return;
	}

	int32_t Selection = ArmorMaterials.SelectedIndex();
	UpdatingArmor = true;
	ArmorMaterials.Items().Clear();

	for (uint32_t Index = 0; Index < ActiveMesh->Materials.size(); ++Index)
	{
		MeshMaterial& Material = ActiveMesh->Materials[Index];

		if (decltype(ArmorFields)::iterator Found = ArmorFields.find(Index); Found != ArmorFields.end())
		{
			Material.Thickness =
				std::stof(VehicleWorkspace::Resolve(VehicleData.Document(Found->second.Document).Current,
													Found->second.Address)
							  .Value);
		}

		ArmorMaterials.Items().Append(UiLayout::ListRow(UiText::HString(
			Material.Component + " / " + Material.Zone + " · " + ThicknessText(Material.Thickness) + " mm")));
	}

	if (Selection >= 0 && size_t(Selection) < ActiveMesh->Materials.size())
	{
		ArmorMaterials.SelectedIndex(Selection);
	}

	UpdatingArmor = false;
	if (ModelView)
	{
		ModelView->SelectMaterial(Selection >= 0 ? uint32_t(Selection) : UINT32_MAX);
	}
}

void EditorWindow::SelectArmorMaterial(std::shared_ptr<uint32_t> const& EditingMaterial, int Index)
{
	if (UpdatingArmor)
	{
		return;
	}

	if (!FlushTextEdits(true, get_abi(ArmorThickness)))
	{
		UpdatingArmor = true;
		ArmorMaterials.SelectedIndex(*EditingMaterial == UINT32_MAX ? -1 : int(*EditingMaterial));
		UpdatingArmor = false;
		return;
	}

	if (!ActiveMesh || Index < 0 || size_t(Index) >= ActiveMesh->Materials.size())
	{
		return;
	}

	UpdatingArmor = true;
	decltype(ArmorFields)::iterator Found = ArmorFields.find(uint32_t(Index));
	ArmorThickness.IsReadOnly(GameProcess::IsRunning() || Found == ArmorFields.end());
	std::string Value = Found == ArmorFields.end()
							? ThicknessText(ActiveMesh->Materials[Index].Thickness)
							: VehicleWorkspace::Resolve(VehicleData.Document(Found->second.Document).Current,
														Found->second.Address)
								  .Value;
	ArmorThickness.Text(UiText::HString(Value));
	*EditingMaterial = uint32_t(Index);

	if (Found != ArmorFields.end())
	{
		std::string Description = Found->second.Document + Found->second.DisplayPath;
		for (std::string const& Name : Found->second.SharedVehicles)
		{
			Description += "\n" + Name;
		}

		ArmorInfo.Text(UiText::HString(Description));
	}
	else
	{
		ArmorInfo.Text(Tr("Armor.Unmapped"));
	}

	if (ModelView)
	{
		ModelView->SelectMaterial(uint32_t(Index));
	}

	UpdatingArmor = false;
}

void EditorWindow::UpdateArmorThickness(uint32_t Index)
{
	if (!ArmorVisible() || !ActiveMesh || Index >= ActiveMesh->Materials.size() ||
		LoadedVehicle != GameCatalog.GetVehicles()[ActiveVehicle].Name)
	{
		return;
	}

	decltype(ArmorFields)::iterator Found = ArmorFields.find(uint32_t(Index));
	if (Found == ArmorFields.end())
	{
		return;
	}

	if (VehicleWorkspace::Resolve(VehicleData.Document(Found->second.Document).Current, Found->second.Address)
			.Value == UiText::String(ArmorThickness.Text()))
	{
		return;
	}

	VehicleData.Edit(GameCatalog.GetVehicles()[ActiveVehicle], Found->second.Document, Found->second.Address,
					 UiText::String(ArmorThickness.Text()));
	// Refresh the drawing without replacing the active text box or moving its caret.
	ActiveMesh->Materials[Index].Thickness = std::stof(UiText::String(ArmorThickness.Text()));
	ArmorMaterials.Items().GetAt(Index).as<ListViewItem>().Content(box_value(
		UiText::HString(ActiveMesh->Materials[Index].Component + " / " + ActiveMesh->Materials[Index].Zone +
						" · " + UiText::String(ArmorThickness.Text()) + " mm")));
	ModelView->SelectMaterial(uint32_t(ArmorMaterials.SelectedIndex()));
	SetStatus(Tr("Vehicle.Cached"));
}
