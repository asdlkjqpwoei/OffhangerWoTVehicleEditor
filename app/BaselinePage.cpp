#include "EditorWindow.h"

using Controls::Button;
using Controls::Grid;
using winrt::fire_and_forget;
using winrt::resume_background;

Grid EditorWindow::BuildBaselinePage()
{
	Controls::Grid Page = UiLayout::Rows({UiLayout::Star(), UiLayout::Auto(), UiLayout::Star()});
	Controls::StackPanel Content = UiLayout::Stack(false, 18);
	Content.MaxWidth(760);
	Content.Margin({30, 20, 30, 20});
	Content.HorizontalAlignment(Xaml::HorizontalAlignment::Center);
	Content.Children().Append(UiLayout::Label(Tr("Baseline.Title"), 28));
	Content.Children().Append(UiLayout::Label(Tr("Baseline.Description"), 15));
	Controls::Grid Choices = UiLayout::Columns({UiLayout::Star(), UiLayout::Star()});
	Controls::Button File =
		Button("Baseline.File", std::bind_front(&EditorWindow::ImportBaseline, this, false));
	Controls::Button Game =
		Button("Baseline.Game", std::bind_front(&EditorWindow::ImportBaseline, this, true));

	for (Controls::Button Item : {File, Game})
	{
		Item.HorizontalAlignment(Xaml::HorizontalAlignment::Stretch);
		Item.MinHeight(46);
	}

	Choices.Children().Append(File);
	Grid::SetColumn(Game, 1);
	Choices.Children().Append(Game);
	Content.Children().Append(Choices);
	Content.Children().Append(
		UiLayout::Label(Tr("Baseline.Location") +
							UiText::HString(FileIO::PathUtf8(UiFiles::ApplicationFolder() / L"script.pkg")),
						12));
	if (!BaselineError.empty())
	{
		Content.Children().Append(UiLayout::Label(UiText::HString(BaselineError), 12));
	}

	Grid::SetRow(Content, 1);
	Page.Children().Append(Content);

	return Page;
}

fire_and_forget EditorWindow::ImportBaseline(bool FromGame)
{
	std::shared_ptr<EditorWindow> Lifetime = shared_from_this();
	if (Working)
	{
		co_return;
	}

	try
	{
		GameProcess::EnsureWritesAllowed();
		FileSystem::path Selected = UiFiles::PickFile(Window, false, L"Original client scripts",
													  FromGame ? L"*" : L"*.pkg", L"", FromGame);
		if (Selected.empty())
		{
			co_return;
		}

		FileSystem::path Source = Selected;

		if (FromGame)
		{
			Source = Selected / L"res/packages/scripts.pkg";
			if (!FileSystem::is_regular_file(Source))
			{
				Source = Selected / L"res/packages/script.pkg";
			}

		}

		if (!FileSystem::is_regular_file(Source))
		{
			throw std::runtime_error(UiText::String(Tr("Baseline.NotFound")));
		}

		SetWorking(true, "Baseline.Importing");
		winrt::apartment_context UiThread;
		FileSystem::path Target = UiFiles::ApplicationFolder() / L"script.pkg";
		std::exception_ptr Failure;
		std::shared_ptr<DefaultResources const> Installed;
		co_await resume_background();

		try
		{
			DefaultResources::Install(Source, Target);
			Installed = std::make_shared<DefaultResources>(Target);
		}
		catch (...)
		{
			Failure = std::current_exception();
		}

		co_await UiThread;
		SetWorking(false);
		if (Failure)
		{
			std::rethrow_exception(Failure);
		}

		NativeDefaults = std::move(Installed);
		BaselineError.clear();

		if (FromGame)
		{
			Preferences.GameFolder = Selected;
		}
		else
		{
			FileSystem::path Game = Source.parent_path().parent_path().parent_path();
			if (FileSystem::is_regular_file(Game / L"paths.xml"))
			{
				Preferences.GameFolder = Game;
			}

		}

		if (!GameProcess::IsRunning())
		{
			Preferences.Save();
		}

		CurrentPage = 0;
		BuildShell();
		SetStatus(Tr("Baseline.Ready"));
		co_await RestoreSession();
		if (CloseRequested)
		{
			RequestClose();
		}

	}
	catch (...)
	{
		SetWorking(false);

		if (CloseRequested)
		{
			RequestClose();
		}
		else
		{
			Run(RethrowCurrentException);
		}

	}
}
