#pragma once
#include <functional>
#include <chrono>
#include "Json.hpp"

// GML builtins may only be called from the game thread. HTTP threads queue work here,
// and the frame callback runs it via Pump().
namespace GameThread
{
	// Queues Work and blocks until the game thread ran it. Rethrows exceptions thrown by Work.
	// Throws std::runtime_error if the game doesn't pick it up within Timeout (paused, loading, shutting down).
	Json Run(std::function<Json()> Work, std::chrono::milliseconds Timeout = std::chrono::seconds(10));

	// Runs every queued job, call this from the game thread only
	void Pump();

	// Fails all queued jobs and makes further Run() calls fail immediately
	void Shutdown();
}
