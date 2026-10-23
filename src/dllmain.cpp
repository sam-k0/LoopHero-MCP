#include <Windows.h>
#include <memory>
#include "Plugin.hpp"
#include "GameThread.hpp"
#include "GameTools.hpp"
#include "HttpServer.hpp"
#include "McpServer.hpp"

static CallbackAttributes_t* g_pFrameCallback = nullptr;
static std::unique_ptr<McpServer> g_Mcp;
static HttpServer g_Http;

static const char* MCP_INSTRUCTIONS =
	"Reads and changes the state of a running Loop Hero game (GameMaker, through YYToolkit). "
	"Start with game_overview to see which objects are alive. Useful objects: o_hero (the hero during an expedition), "
	"o_enemy, o_card (cards in hand), o_item (inventory and equipment), o_road (loop tiles), o_controller and o_camp_controller. "
	"Use list_instances to get instance ids, then get_variables to read them; the global variables hold most of the run state. "
	"set_variable and call_function change the live game, so confirm with the user first.";

// options.ini next to the game executable
static std::string GetOptionsPath()
{
	char Path[MAX_PATH] = { 0 };
	GetModuleFileNameA(nullptr, Path, MAX_PATH);

	std::string Result(Path);
	Result.erase(Result.find_last_of("\\/") + 1);
	return Result + "options.ini";
}

// Reads [MCP] Key, writing Default there first so the setting is easy to find
static std::string ReadSetting(const char* Key, const char* Default)
{
	std::string Path = GetOptionsPath();
	char Value[256] = { 0 };
	if (!GetPrivateProfileStringA("MCP", Key, nullptr, Value, sizeof(Value), Path.c_str()))
	{
		WritePrivateProfileStringA("MCP", Key, Default, Path.c_str());
		return Default;
	}
	return Value;
}

// Runs on the game thread once per frame, so this is where queued tool calls touch the game
static YYTKStatus FrameCallback(YYTKEventBase* pEvent, void* OptionalArgument)
{
	GameThread::Pump();
	return YYTK_OK;
}

static YYTKStatus PluginUnload()
{
	GameThread::Shutdown();
	g_Http.Stop();

	if (g_pFrameCallback)
		PmRemoveCallback(g_pFrameCallback);

	Misc::Print("Stopped");
	return YYTK_OK;
}

DllExport YYTKStatus PluginEntry(YYTKPlugin* PluginObject)
{
	PluginObject->PluginUnload = PluginUnload;

	PluginAttributes_t* PluginAttributes = nullptr;
	if (YYTKStatus Status = PmGetPluginAttributes(PluginObject, PluginAttributes))
	{
		Misc::Print("PmGetPluginAttributes failed with " + std::to_string(Status), CLR_RED);
		return YYTK_FAIL;
	}

	if (YYTKStatus Status = PmCreateCallback(PluginAttributes, g_pFrameCallback, FrameCallback, EVT_PRESENT, nullptr))
	{
		Misc::Print("PmCreateCallback failed with " + std::to_string(Status), CLR_RED);
		return YYTK_FAIL;
	}

	g_Mcp = std::make_unique<McpServer>("loophero-mcp", gPluginVersion, MCP_INSTRUCTIONS);
	RegisterGameTools(*g_Mcp);

	std::string Bind = ReadSetting("Bind", "127.0.0.1");
	int Port = atoi(ReadSetting("Port", "8787").c_str());
	if (Port <= 0 || Port > 65535)
	{
		Misc::Print("Invalid [MCP] Port in options.ini, using 8787", CLR_RED);
		Port = 8787;
	}

	std::string Error;
	if (!g_Http.Start(Bind, static_cast<unsigned short>(Port), [](const HttpRequest& Request) { return g_Mcp->HandleHttp(Request); }, Error))
	{
		Misc::Print(Error, CLR_RED);
		return YYTK_OK; // keep the plugin loaded, it just won't serve anything
	}

	Misc::Print("MCP server listening on http://" + Bind + ":" + std::to_string(Port) + "/mcp", CLR_GREEN);
	return YYTK_OK;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved)
{
	return TRUE;
}
