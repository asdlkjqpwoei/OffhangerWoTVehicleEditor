#include "EditorWindow.h"

using Controls::Button;
using Controls::Grid;
using Controls::TextBox;
using Controls::TreeView;
using Controls::TreeViewExpandingEventArgs;
using Controls::TreeViewItemInvokedEventArgs;
using Controls::TreeViewNode;
using winrt::box_value;
using winrt::fire_and_forget;
using winrt::get_abi;
using winrt::hstring;

void EditorWindow::ApplyXml()
{
	if (ActiveDocument.empty())
	{
		return;
	}

	std::vector<VehicleValue> Changes;
	::Vehicle const& Vehicle = GameCatalog.GetVehicles().at(ActiveVehicle);

	for (const std::pair<std::string const, EditorWindow::XmlPending>& Pair : XmlDrafts)
	{
		const EditorWindow::XmlPending& Draft = Pair.second;

		if (Draft.Field.Document == ActiveDocument)
		{
			VehicleValue Field = Draft.Field;
			Field.Address =
				VehicleWorkspace::Locate(VehicleData.Document(ActiveDocument).Current, Draft.Names);
			if (VehicleWorkspace::Resolve(VehicleData.Document(ActiveDocument).Current, Field.Address)
					.Value != Draft.Before)
			{
				throw std::runtime_error(UiText::String(Tr("Xml.ConcurrentChange")));
			}

			Changes.push_back(std::move(Field));
		}

	}

	VehicleData.EditBatch(Vehicle, Changes);
	std::erase_if(XmlDrafts, std::bind_front(IsXmlDraftForDocument, std::cref(ActiveDocument)));
	RefreshXmlTree();
	RefreshVehicles();
	SetStatus(Tr("Xml.Applied"));
}

Grid EditorWindow::BuildXmlPage()
{
	Controls::Grid Page = UiLayout::Rows({UiLayout::Auto(), UiLayout::Auto(), UiLayout::Star()});
	Controls::StackPanel Commands = UiLayout::Stack(true, 8);
	Commands.Children().Append(Button("Xml.Apply", std::bind_front(&EditorWindow::ApplyXml, this)));
	Commands.Children().Append(Button("Xml.Reset", std::bind_front(&EditorWindow::ResetXml, this)));
	Page.Children().Append(Commands);
	VehicleDocuments.clear();
	DocumentList = UiLayout::Combo({});
	::Vehicle const& Vehicle = GameCatalog.GetVehicles().at(ActiveVehicle);

	for (DocumentScope const& Scope : VehicleData.VehicleScopes(Vehicle))
	{
		if (std::find(VehicleDocuments.begin(), VehicleDocuments.end(), Scope.Path) == VehicleDocuments.end())
		{
			VehicleDocuments.push_back(Scope.Path);
			DocumentList.Items().Append(box_value(UiText::HString(Scope.Path)));
		}

	}

	Grid::SetRow(DocumentList, 1);
	Page.Children().Append(DocumentList);
	Controls::Grid Body = UiLayout::Columns({UiLayout::Star(3), UiLayout::Star(2)});
	Grid::SetRow(Body, 2);
	Page.Children().Append(Body);
	XmlTree = TreeView();
	XmlTree.SelectionMode(Controls::TreeViewSelectionMode::Single);
	Body.Children().Append(XmlTree);
	Controls::StackPanel Inspector = UiLayout::Stack(false, 10);
	Grid::SetColumn(Inspector, 1);
	Body.Children().Append(Inspector);
	XmlPath = UiLayout::Label(L"", 12);
	XmlPath.IsTextSelectionEnabled(true);
	Inspector.Children().Append(XmlPath);
	XmlValue = TextBox();
	XmlValue.AcceptsReturn(true);
	XmlValue.TextWrapping(Xaml::TextWrapping::Wrap);
	XmlValue.MaxHeight(250);
	XmlValue.IsReadOnly(true);
	Inspector.Children().Append(XmlValue);
	XmlHint = UiLayout::Label(Tr("Xml.ChooseNode"), 12);
	Inspector.Children().Append(XmlHint);

	XmlTree.Expanding(std::bind(&EditorWindow::OnXmlNodeExpanding, this, std::placeholders::_2));

	XmlTree.ItemInvoked(
		std::bind(&EditorWindow::OnXmlNodeInvoked, this, std::placeholders::_1, std::placeholders::_2));

	XmlValue.TextChanged(std::bind(&EditorWindow::OnXmlTextChanged, this));

	DocumentList.SelectionChanged(std::bind(&EditorWindow::OnXmlDocumentChanged, this));

	std::vector<std::string>::iterator Previous =
		std::find(VehicleDocuments.begin(), VehicleDocuments.end(), ActiveDocument);

	if (!VehicleDocuments.empty())
	{
		DocumentList.SelectedIndex(
			Previous == VehicleDocuments.end() ? 0 : int(Previous - VehicleDocuments.begin()));
		// Appending the first ComboBox item can select it before the handler
		// is connected. Initialize explicitly rather than relying on an event.
		ActiveDocument = VehicleDocuments.at(DocumentList.SelectedIndex());
		RefreshXmlTree();
	}

	return Page;
}

void EditorWindow::ExpandSelectedXmlNode(Controls::TreeViewExpandingEventArgs const& Event)
{
	Controls::TreeViewNode Parent = Event.Node();
	NodeAddress Address = TreeAddresses.at(get_abi(Parent));
	if (Parent.HasUnrealizedChildren())
	{
		ExpandXml(Parent, Address);
	}
}

void EditorWindow::ExpandXml(TreeViewNode const& Parent, NodeAddress const& Address)
{
	Section const& Node = VehicleWorkspace::Resolve(VehicleData.Document(ActiveDocument).Current, Address);
	Parent.Children().Clear();

	for (size_t Index = 0; Index < Node.Children.size(); ++Index)
	{
		NodeAddress Child = Address;
		Child.push_back(Index);
		Parent.Children().Append(XmlNode(Child));
	}

	Parent.HasUnrealizedChildren(false);
}

bool EditorWindow::IsXmlDraftForDocument(std::string const& Document,
										 std::pair<std::string const, XmlPending> const& Pair)
{
	return Pair.second.Field.Document == Document;
}

void EditorWindow::OnXmlDocumentChanged()
{
	Run(std::bind_front(&EditorWindow::ShowSelectedXmlDocument, this));
}

void EditorWindow::OnXmlNodeExpanding(TreeViewExpandingEventArgs const& Event)
{
	Run(std::bind_front(&EditorWindow::ExpandSelectedXmlNode, this, std::cref(Event)));
}

void EditorWindow::OnXmlNodeInvoked(TreeView const& Sender, TreeViewItemInvokedEventArgs const& Event)
{
	Run(std::bind_front(&EditorWindow::SelectInvokedXmlNode, this, std::cref(Sender), std::cref(Event)));
}

void EditorWindow::OnXmlTextChanged()
{
	if (UpdatingXml || !SelectedXmlNode || XmlValue.IsReadOnly() ||
		ActiveVehicle >= GameCatalog.GetVehicles().size())
	{
		return;
	}

	::Vehicle const& Vehicle = GameCatalog.GetVehicles()[ActiveVehicle];
	DataSection& Data = VehicleData.Document(ActiveDocument).Current;
	NamedAddress Names = VehicleWorkspace::Names(Data, SelectedXmlAddress);
	std::string Key = ActiveDocument + VehicleWorkspace::Display(Names);
	std::string Text = UiText::String(XmlValue.Text());
	Section const& Node = VehicleWorkspace::Resolve(Data, SelectedXmlAddress);

	if (Text == Node.Value)
	{
		XmlDrafts.erase(Key);
	}
	else
	{
		VehicleValue Field{ActiveDocument,	  VehicleWorkspace::Display(Names), Text, "", "",
						   SelectedXmlAddress};

		if (!XmlDrafts.contains(Key))
		{
			XmlDrafts[Key] = {Vehicle.Name, Field, Node.Value, Names};
		}
		else
		{
			XmlDrafts[Key].Field.Value = Text;
		}

	}

	SelectedXmlNode.Content(box_value(UiText::HString(Node.Name + " = " + Text.substr(0, 100))));
	XmlHint.Text(Tr("Xml.Pending") + UiText::HString(std::to_string(XmlDrafts.size())));
}

void EditorWindow::RefreshXmlTree()
{
	UpdatingXml = true;
	SelectedXmlNode = nullptr;
	XmlValue.Text(L"");
	XmlValue.IsReadOnly(true);
	XmlPath.Text(L"");
	XmlHint.Text(Tr("Xml.ChooseNode"));
	XmlTree.RootNodes().Clear();
	TreeAddresses.clear();

	for (DocumentScope const& Scope : VehicleData.VehicleScopes(GameCatalog.GetVehicles().at(ActiveVehicle)))
	{
		if (FileIO::NormalizeResourcePath(Scope.Path) == FileIO::NormalizeResourcePath(ActiveDocument))
		{
			Controls::TreeViewNode Node = XmlNode(Scope.Root);
			XmlTree.RootNodes().Append(Node);
			ExpandXml(Node, Scope.Root);
			Node.IsExpanded(true);
		}

	}

	UpdatingXml = false;
}

fire_and_forget EditorWindow::ResetXml()
{
	std::shared_ptr<EditorWindow> Lifetime = shared_from_this();

	try
	{
		if (ActiveDocument.empty())
		{
			co_return;
		}

		if (!(co_await Confirm(Tr("Xml.Reset"),
							   Tr("Xml.ResetWarning") + L"\n" + UiText::HString(ActiveDocument))))
		{
			co_return;
		}

		VehicleData.ResetDocument(ActiveDocument);
		std::erase_if(XmlDrafts, std::bind_front(IsXmlDraftForDocument, std::cref(ActiveDocument)));
		RefreshXmlTree();
		SetStatus(Tr("Vehicle.Cached"));
	}
	catch (...)
	{
		Run(RethrowCurrentException);
	}
}

void EditorWindow::SelectInvokedXmlNode(Controls::TreeView const& Sender,
										Controls::TreeViewItemInvokedEventArgs const& Event)
{
	if (Controls::TreeViewNode Node = Event.InvokedItem().try_as<TreeViewNode>())
	{
		SelectXml(Node);
	}
	else if (Controls::TreeViewNode Selected = Sender.SelectedNode())
	{
		SelectXml(Selected);
	}
}

void EditorWindow::SelectXml(TreeViewNode const& Node)
{
	SelectedXmlNode = Node;
	SelectedXmlAddress = TreeAddresses.at(get_abi(Node));
	DataSection const& Data = VehicleData.Document(ActiveDocument).Current;
	Section const& Value = VehicleWorkspace::Resolve(Data, SelectedXmlAddress);
	std::string Key =
		ActiveDocument + VehicleWorkspace::Display(VehicleWorkspace::Names(Data, SelectedXmlAddress));
	UpdatingXml = true;
	XmlPath.Text(UiText::HString(Key));
	XmlValue.IsReadOnly(GameProcess::IsRunning() || VehicleWorkspace::IsReadOnly(Value));
	decltype(XmlDrafts)::iterator Found = XmlDrafts.find(Key);
	XmlValue.Text(UiText::HString(Found == XmlDrafts.end() ? Value.Value : Found->second.Field.Value));
	XmlHint.Text(XmlValue.IsReadOnly() ? Tr("Xml.ReadOnly") : hstring{});
	UpdatingXml = false;
}

void EditorWindow::ShowSelectedXmlDocument()
{
	int32_t Index = DocumentList.SelectedIndex();

	if (Index >= 0)
	{
		ActiveDocument = VehicleDocuments.at(Index);
		RefreshXmlTree();
	}
}

TreeViewNode EditorWindow::XmlNode(NodeAddress const& Address)
{
	DataSection const& Data = VehicleData.Document(ActiveDocument).Current;
	Section const& Node = VehicleWorkspace::Resolve(Data, Address);
	TreeViewNode Item;
	std::string Key = ActiveDocument + VehicleWorkspace::Display(VehicleWorkspace::Names(Data, Address));
	decltype(XmlDrafts)::iterator Found = XmlDrafts.find(Key);
	std::string Value = Found == XmlDrafts.end() ? Node.Value : Found->second.Field.Value;
	Item.Content(box_value(UiText::HString(Node.Name + (Value.empty() ? "" : " = " + Value.substr(0, 100)))));
	Item.HasUnrealizedChildren(!Node.Children.empty());
	TreeAddresses[get_abi(Item)] = Address;

	return Item;
}
