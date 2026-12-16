#include "EditorWindow.h"

using winrt::hresult_error;
using winrt::resume_background;

IAsyncAction EditorWindow::OpenSavePath(FileSystem::path Path)
{
	std::shared_ptr<EditorWindow> Lifetime = shared_from_this();

	if (Working)
	{
		co_return;
	}

	SetWorking(true, "Session.LoadingSave");
	winrt::apartment_context UiThread;
	SaveSession Loaded;
	std::exception_ptr Failure;
	co_await resume_background();

	try
	{
		Loaded.Open(Path);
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

	SaveData = std::move(Loaded);
	Preferences.LastSave = Path;

	if (!GameProcess::IsRunning())
	{
		Preferences.Save();
	}

	RefreshSave();
	SetStatus(Tr("Save.SaveLoaded"));
}

IAsyncAction EditorWindow::RestoreSession()
{
	std::shared_ptr<EditorWindow> Lifetime = shared_from_this();

	if (Working || RestoringSession)
	{
		co_return;
	}

	RestoringSession = true;

	try
	{
		FileSystem::path Baseline = UiFiles::ApplicationFolder() / L"script.pkg";

		if (!NativeDefaults && FileSystem::is_regular_file(Baseline))
		{
			SetWorking(true, "Session.Loading");
			winrt::apartment_context UiThread;
			std::shared_ptr<DefaultResources const> Loaded;
			std::exception_ptr Failure;
			co_await resume_background();

			try
			{
				Loaded = std::make_shared<DefaultResources>(Baseline);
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

			NativeDefaults = std::move(Loaded);
			BuildShell();
		}

		if (NativeDefaults && !CloseRequested)
		{
			if (!Preferences.GameFolder.empty())
			{
				co_await ScanGame();
			}

			if (!CloseRequested)
			{
				FileSystem::path Save =
					Preferences.LastSave.empty() ? UiFiles::DefaultSavePath() : Preferences.LastSave;

				if (FileSystem::is_regular_file(Save))
				{
					co_await OpenSavePath(Save);
				}
				else if (!Preferences.LastSave.empty())
				{
					SetStatus(Tr("Session.SaveMissing") + UiText::HString(FileIO::PathUtf8(Save)));
				}
			}
		}
	}
	catch (std::exception const& Error)
	{
		SetWorking(false);
		BaselineError = Error.what();

		if (!NativeDefaults)
		{
			BuildShell();
		}

		SetStatus(UiText::HString(Error.what()));
		Log(Error.what());
	}
	catch (hresult_error const& Error)
	{
		SetWorking(false);
		SetStatus(Error.message());
		Log(UiText::String(Error.message()));
	}

	RestoringSession = false;

	if (CloseRequested)
	{
		RequestClose();
	}
}
