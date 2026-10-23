#include "GameThread.hpp"
#include <deque>
#include <future>
#include <memory>
#include <mutex>
#include <stdexcept>

namespace
{
	struct Job
	{
		std::function<Json()> Work;
		std::promise<Json> Result;
	};

	std::mutex g_Lock;
	std::deque<std::shared_ptr<Job>> g_Queue;
	bool g_ShuttingDown = false;
}

Json GameThread::Run(std::function<Json()> Work, std::chrono::milliseconds Timeout)
{
	auto NewJob = std::make_shared<Job>();
	NewJob->Work = std::move(Work);
	std::future<Json> Result = NewJob->Result.get_future();

	{
		std::lock_guard Lock(g_Lock);
		if (g_ShuttingDown)
			throw std::runtime_error("The plugin is shutting down");
		g_Queue.push_back(NewJob);
	}

	if (Result.wait_for(Timeout) != std::future_status::ready)
	{
		// Drop it if it hasn't started yet, so it doesn't run after the caller gave up
		std::lock_guard Lock(g_Lock);
		for (auto It = g_Queue.begin(); It != g_Queue.end(); ++It)
		{
			if (*It == NewJob)
			{
				g_Queue.erase(It);
				throw std::runtime_error("Timed out waiting for the game thread (is the game frozen or loading?)");
			}
		}
	}

	// Either ready, or the game thread is running it right now
	return Result.get();
}

void GameThread::Pump()
{
	std::deque<std::shared_ptr<Job>> Jobs;
	{
		std::lock_guard Lock(g_Lock);
		Jobs.swap(g_Queue);
	}

	for (auto& CurrentJob : Jobs)
	{
		try
		{
			CurrentJob->Result.set_value(CurrentJob->Work());
		}
		catch (...)
		{
			CurrentJob->Result.set_exception(std::current_exception());
		}
	}
}

void GameThread::Shutdown()
{
	std::deque<std::shared_ptr<Job>> Jobs;
	{
		std::lock_guard Lock(g_Lock);
		g_ShuttingDown = true;
		Jobs.swap(g_Queue);
	}

	for (auto& CurrentJob : Jobs)
		CurrentJob->Result.set_exception(std::make_exception_ptr(std::runtime_error("The plugin is shutting down")));
}
