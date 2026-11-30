#include "EditorWindow.h"

using winrt::resume_background;

IAsyncAction EditorWindow::ChangeGameFiles(bool Reset)
{
	std::shared_ptr<EditorWindow> Lifetime = shared_from_this();
	if (Working)
	{
		co_return;
	}

	try
	{
		RequireTextEdits();
		if (GameCatalog.GetVehicles().empty())
		{
			throw std::runtime_error(UiText::String(Tr("Vehicle.LoadFirst")));
		}

		if (!Reset && !XmlDrafts.empty())
		{
			throw std::runtime_error(UiText::String(Tr("Xml.ApplyBeforeSave")));
		}

		SetWorking(true, "Progress.validate");
		CancelWork = false;
		winrt::apartment_context UiThread;
		std::vector<std::string> Paths;
		std::exception_ptr Failure;

		if (!Reset)
		{
			co_await resume_background();

			try
			{
				Paths = VehicleData.PreviewSave();
			}
			catch (...)
			{
				Failure = std::current_exception();
			}

			co_await UiThread;
			if (Failure)
			{
				std::rethrow_exception(Failure);
			}

		}

		if (!Reset && Paths.empty())
		{
			SetWorking(false, "Vehicle.NothingToSave");
		}
		else
		{
			std::string Description =
				UiText::String(Reset ? Tr("Vehicle.ResetAllWarning") : Tr("Vehicle.ApplyWarning"));
			Description += "\n" + FileIO::PathUtf8(Preferences.OverrideFolder) + "\n";

			if (Reset)
			{
				Description += std::to_string(VehicleData.AppliedCount());
			}
			else
			{
				for (std::string const& Path : Paths)
				{
					Description += "\n" + Path;
				}

			}

			bool Accepted =
				!CloseRequested && co_await Confirm(Tr(Reset ? "Vehicle.ResetAll" : "Vehicle.Save"),
													UiText::HString(Description));

			if (!Accepted || CloseRequested)
			{
				SetWorking(false, "General.Ready");
			}
			else
			{
				DeactivateArmor();
				WorkProgress.IsIndeterminate(false);
				WorkProgress.Value(0);
				winrt::Microsoft::UI::Dispatching::DispatcherQueue Queue = Root.DispatcherQueue();

				VehicleWorkspace::Progress Report = std::bind_front(ReportWorkspaceProgress, Lifetime, Queue);

				co_await resume_background();

				try
				{
					if (Reset)
					{
						VehicleData.ResetAll(Report);
					}
					else
					{
						VehicleData.SaveToGame(Report);
					}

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

				if (Reset)
				{
					XmlDrafts.clear();
				}

				ActivateVehicleTab(CurrentVehicleTab);
				winrt::hstring Status = Tr(Reset ? "Vehicle.ResetDone" : "Vehicle.Saved");
				GameCacheResult const& Cache = VehicleData.LastCacheRefresh();
				if (Cache.Method == GameCacheMethod::Invalidated)
				{
					Status = Reset ? Status + L" · " + Tr("Cache.Invalidated") : Tr("Cache.Invalidated");
				}

				SetStatus(Status);
				if (!Cache.Detail.empty())
				{
					Log(Cache.Detail);
				}

			}

		}

	}
	catch (...)
	{
		SetWorking(false);
		Run(RethrowCurrentException);
	}

	if (CloseRequested)
	{
		RequestClose();
	}
}

void EditorWindow::ReportWorkspaceProgress(std::shared_ptr<EditorWindow> const& Lifetime,
										   winrt::Microsoft::UI::Dispatching::DispatcherQueue const& Queue,
										   std::string const& Stage, size_t Completed, size_t Total)
{
	Queue.TryEnqueue(
		std::bind_front(&EditorWindow::ShowWorkspaceProgress, Lifetime, Stage, Completed, Total));
}

void EditorWindow::ShowWorkspaceProgress(std::string const& Stage, size_t Completed, size_t Total)
{
	if (!Working)
	{
		return;
	}

	WorkProgress.IsIndeterminate(false);
	WorkProgress.Value(Total ? 100.0 * Completed / Total : 0);
	winrt::hstring Caption = Tr(("Progress." + Stage).c_str());
	SetStatus(Caption + L" · " + UiText::HString(std::to_string(Completed) + " / " + std::to_string(Total)));
}
