#include <Windows.h>
#include <algorithm>
#include <cctype>
#include <memory>
#include "Plugin.hpp"
#include "GameThread.hpp"
#include "GameTools.hpp"
#include "HttpServer.hpp"
#include "InstanceContext.hpp"
#include "McpServer.hpp"

static CallbackAttributes_t* g_pFrameCallback = nullptr;
static CallbackAttributes_t* g_pCodeCallback = nullptr;
static std::unique_ptr<McpServer> g_Mcp;
static HttpServer g_Http;

static const char* MCP_INSTRUCTIONS =
	"Reads and changes the state of a running Loop Hero game (GameMaker, through YYToolkit).";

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

// True/1/yes/on enable a boolean setting, anything else disables it
static bool ReadBoolSetting(const char* Key, bool Default)
{
	std::string Value = ReadSetting(Key, Default ? "1" : "0");
	std::transform(Value.begin(), Value.end(), Value.begin(), [](unsigned char c) { return static_cast<char>(tolower(c)); });
	return Value == "1" || Value == "true" || Value == "yes" || Value == "on";
}

// Runs on the game thread once per frame, so this is where queued tool calls touch the game
static YYTKStatus FrameCallback(YYTKEventBase* pEvent, void* OptionalArgument)
{
	GameThread::Pump();
	return YYTK_OK;
}

// Runs before every object event, gives queued work its instance as self
static YYTKStatus CodeCallback(YYTKEventBase* pEvent, void* OptionalArgument)
{
	auto* CodeEvent = static_cast<YYTKCodeEvent*>(pEvent);
	InstanceContext::OnCodeExecute(std::get<0>(CodeEvent->Arguments()));
	return YYTK_OK;
}

static YYTKStatus PluginUnload()
{
	GameThread::Shutdown();
	g_Http.Stop();

	if (g_pFrameCallback)
		PmRemoveCallback(g_pFrameCallback);
	if (g_pCodeCallback)
		PmRemoveCallback(g_pCodeCallback);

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

	if (YYTKStatus Status = PmCreateCallback(PluginAttributes, g_pCodeCallback, CodeCallback, EVT_CODE_EXECUTE, nullptr))
		Misc::Print("PmCreateCallback (code execute) failed with " + std::to_string(Status) + ", the card tools won't work", CLR_RED);

	std::string Instructions = MCP_INSTRUCTIONS;
	std::vector<const ToolCategory*> Enabled;
	for (const ToolCategory& Category : GetToolCategories())
	{
		if (atoi(ReadSetting(Category.Setting, "1").c_str()) == 0)
		{
			Misc::Print(std::string(Category.Setting) + " are disabled in options.ini");
			continue;
		}
		Enabled.push_back(&Category);
		Instructions += std::string(" ") + Category.Instructions;
	}

	g_Mcp = std::make_unique<McpServer>("loophero-mcp", gPluginVersion, Instructions, ReadBoolSetting("Verbose", false));
	for (const ToolCategory* Category : Enabled)
		Category->Register(*g_Mcp);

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
