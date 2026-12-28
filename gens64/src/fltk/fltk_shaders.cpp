// gens64: the slang shaders of RetroArch in gens-fltk (docs/architecture.md, "Video and filters"), through
// librashader, loaded at run time (librashader.so / librashader.dll beside the program; none: no
// shaders, the picture is drawn as before). Graphics > Shaders: a chain of presets (.slangp, or a single
// .slang), each can be switched off; they are joined into one preset (the passes one after another,
// paths absolute, textures and parameters together; PassOutputN / PassFeedbackN of the later presets
// renumbered in copies of their passes). The parameters of the joined preset are set in the same window
// and kept by name. The Prev / Next Render hotkeys (F9 / F10, as Gens.exe) step the last preset of the
// chain through the presets of the shader folder.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#undef min	// core_compat.h (forced): the std headers need theirs
#undef max
#include <map>
#include <string>
#include <vector>
#include <algorithm>
#include <fstream>
#include <sstream>
#include <regex>

#include <FL/Fl.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Multi_Browser.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Scroll.H>
#include <FL/Fl_Value_Slider.H>
#include <FL/Fl_Native_File_Chooser.H>
#include <FL/filename.H>
#include <FL/fl_utf8.h>
#include <FL/fl_draw.H>
#include <FL/gl.h>
#include <FL/glut.H>	// glutGetProcAddress

#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#else
#include <dlfcn.h>
#include <unistd.h>
#include <sys/stat.h>
#endif

#define LIBRA_RUNTIME_OPENGL
#include "librashader_ld.h"
#include "host_temp.h"
#include "host_win_utf8.h"

#include "fltk_gui.h"
#include "core_config.h"

// ---------------------------------------------------------------------------------------------------
// the library

static libra_instance_t lib;
static int lib_state = 0;	// 0 not loaded yet, 1 loaded, -1 missing (or another ABI)

// the folder of the program, with a separator at the end
static std::string program_dir(void)
{
	char path[2048] = "";
#ifdef _WIN32
	wchar_t wpath[2048] = L"";
	GetModuleFileNameW(NULL, wpath, 2047);
	Host_Wide_To_Utf8(wpath, path, sizeof(path));	// UTF-8 (24.12)
#elif defined(__APPLE__)
	return Gui_Program_Dir();	// _NSGetExecutablePath (fltk_main.cpp)
#else
	ssize_t n = readlink("/proc/self/exe", path, sizeof(path) - 1);
	path[n > 0 ? n : 0] = 0;
#endif
	std::string s = path;
	size_t p = s.find_last_of("/\\");
	return p == std::string::npos ? std::string() : s.substr(0, p + 1);
}

#if defined(__APPLE__)
#define LIBRA_FILE "librashader.dylib"	// beside the program or in Contents/Frameworks of the bundle
#elif defined(_WIN32)
#define LIBRA_FILE "librashader.dll"
#else
#define LIBRA_FILE "librashader.so"
#endif
#ifndef _WIN32
void *gens64_librashader_dlopen(void)
{
	std::string beside = program_dir() + LIBRA_FILE;
	void *h = dlopen(beside.c_str(), RTLD_LAZY);
#ifdef __APPLE__
	if (!h)
		h = dlopen((program_dir() + "../Frameworks/" LIBRA_FILE).c_str(), RTLD_LAZY);
#endif
	if (!h)
		h = dlopen(LIBRA_FILE, RTLD_LAZY);
	return h;
}
#endif

static std::string lib_why;	// why there are no shaders

static bool load_library(void)
{
	if (lib_state == 0)
	{
		lib = librashader_load_instance();
		lib_state = lib.instance_loaded && lib.instance_abi_version() == LIBRASHADER_CURRENT_ABI ? 1 : -1;
		if (lib_state < 0)
		{
			const char *name = LIBRA_FILE;
			if (lib.instance_loaded)
				lib_why = tr_fmt("%s is of another ABI (not %d): take librashader 0.12.x", name, (int) LIBRASHADER_CURRENT_ABI);
			else
			{
				lib_why = tr_fmt("no %s beside the program", name);
#ifdef _WIN32
				// there, but not loaded: what it needs is missing (the GitHub release of librashader links
				// D3DX9_43.dll, d3dcompiler_47.dll and the Visual C++ runtime at load time)
				std::string f = program_dir() + name;
				if (fl_access(f.c_str(), 0) == 0)
					lib_why = tr("librashader.dll could not be loaded: it needs the Visual C++ 2015-2022 Redistributable "
						"(x64), D3DX9_43.dll (DirectX End-User Runtime, June 2010) and d3dcompiler_47.dll");
#endif
			}
			fprintf(stderr, "gens-fltk: %s: no shaders\n", lib_why.c_str());
		}
	}
	return lib_state > 0;
}

bool Shaders_Available(void) { return load_library(); }

static std::string error_text(libra_error_t err)
{
	std::string s = tr("unknown error");
	if (!err)
		return "";
	char *msg = NULL;
	if (lib.error_write(err, &msg) == 0 && msg)
	{
		s = msg;
		lib.error_free_string(&msg);
	}
	lib.error_free(&err);
	return s;
}

// OpenGL functions for librashader (glow): the extension loader, on Windows also opengl32.dll (OpenGL 1.1)
static const void *gl_loader(const char *name)
{
	void *f = (void *) glutGetProcAddress(name);
#ifdef _WIN32
	if (!f || f == (void *) 1 || f == (void *) 2 || f == (void *) 3 || f == (void *) -1)
		f = (void *) GetProcAddress(GetModuleHandleA("opengl32.dll"), name);
#endif
	return f;
}

// ---------------------------------------------------------------------------------------------------
// the chain

struct Shader_Entry { std::string path; bool on; };
struct Shader_Param { std::string name, desc; float initial, minimum, maximum, step, value; };

char Shader_Dir[1024];			// [FLTK] Shaders path (empty: "shaders" beside the program)
static std::string add_dir;		// 28.12: [Shaders] Add Folder: where the last presets were added from
static std::vector<Shader_Entry> chain;
static std::map<std::string, float> param_values;	// [Shaders] Parameter1..: set by the user
static std::vector<Shader_Param> params;		// those of the joined preset
static libra_gl_filter_chain_t gl_chain;
static bool chain_dirty = true;
static std::string chain_error;
static int chain_passes = 0;
static void dialog_update(void);

static std::string absolute_dir(std::string d)
{
	char out[2048];
	fl_filename_absolute(out, sizeof(out), d.c_str());	// a relative path: from the folder of gens.cfg (the current one)
	d = out;
	if (!d.empty() && d.back() != '/' && d.back() != '\\')
		d += '/';
	return d;
}

static bool is_dir(const std::string &d) { return fl_filename_isdir(d.c_str()) != 0; }

// the presets that come with the program (20.12): "shaders" beside it, or <prefix>/share/gens64/shaders
// of a package (/usr/bin -> /usr/share); only read
std::string Shader_Builtin_Folder(void)
{
	std::string exe = program_dir();
	if (is_dir(exe + "shaders"))
		return absolute_dir(exe + "shaders");
	if (is_dir(exe + "../share/gens64/shaders"))
		return absolute_dir(exe + "../share/gens64/shaders");
	if (is_dir(exe + "../Resources/shaders"))	// macOS: Gens64.app/Contents/Resources (25.12)
		return absolute_dir(exe + "../Resources/shaders");
	return absolute_dir(exe + "shaders");
}

// the folder of the user's own presets ([FLTK] Shaders path; Add opens there); not set: the built-in one
std::string Shader_Folder(void)
{
	return Shader_Dir[0] ? absolute_dir(Shader_Dir) : Shader_Builtin_Folder();
}

static bool any_on(void)
{
	for (const Shader_Entry &e : chain)
		if (e.on)
			return true;
	return false;
}

bool Shaders_Active(void)
{
	return any_on() && load_library() && chain_error.empty();
}

void Shaders_Changed(void)
{
	chain_dirty = true;
	chain_error.clear();
	Gui_Redraw_Screen();
}

// ---------------------------------------------------------------------------------------------------
// reading presets (RetroArch's format: key = value, #reference "other.slangp")

static std::string dir_of(const std::string &path)
{
	size_t p = path.find_last_of("/\\");
	return p == std::string::npos ? std::string() : path.substr(0, p + 1);
}

static bool is_absolute(const std::string &p)
{
	return !p.empty() && (p[0] == '/' || p[0] == '\\' || (p.size() > 1 && p[1] == ':'));
}

static std::string join(const std::string &dir, const std::string &rel)
{
	std::string r = is_absolute(rel) ? rel : dir + rel;
	std::replace(r.begin(), r.end(), '\\', '/');
	return r;
}

static std::string trim(const std::string &s)
{
	size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
	return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

static std::string unquote(std::string v)
{
	v = trim(v);
	if (!v.empty() && v[0] == '"')
	{
		size_t e = v.find('"', 1);
		return v.substr(1, e == std::string::npos ? std::string::npos : e - 1);
	}
	size_t c = v.find('#');	// a comment after the value
	if (c != std::string::npos)
		v = trim(v.substr(0, c));
	return v;
}

struct Preset
{
	std::vector<std::map<std::string, std::string>> passes;	// "shader" (absolute) and the other keys of a pass
	std::vector<std::string> texture_names;
	std::map<std::string, std::map<std::string, std::string>> textures;	// "" = path, "_linear" ...
	std::vector<std::pair<std::string, std::string>> values;	// parameter values, in order
};

static const char *const PASS_KEYS[] = { "shader", "filter_linear", "wrap_mode", "mipmap_input", "alias",
	"float_framebuffer", "srgb_framebuffer", "scale_type", "scale_type_x", "scale_type_y", "scale", "scale_x",
	"scale_y", "frame_count_mod", NULL };
static const char *const TEXTURE_SUFFIXES[] = { "_linear", "_wrap_mode", "_mipmap", NULL };

static bool pass_key(const std::string &k, std::string &base, int &index)
{
	size_t d = k.size();
	while (d > 0 && isdigit((unsigned char) k[d - 1]))
		d--;
	if (d == k.size() || d == 0)
		return false;
	base = k.substr(0, d);
	for (int i = 0; PASS_KEYS[i]; i++)
		if (base == PASS_KEYS[i])
		{
			index = atoi(k.c_str() + d);
			return true;
		}
	return false;
}

static bool read_preset(const std::string &path, Preset &p, std::string &err, int depth = 0)
{
	if (depth > 16)
	{
		err = "#reference too deep: " + path;
		return false;
	}
	std::string dir = dir_of(path);
	size_t dot = path.find_last_of('.');
	if (dot != std::string::npos && path.substr(dot) == ".slang")	// a single shader: a preset of one pass
	{
		std::map<std::string, std::string> pass;
		pass["shader"] = join("", path);
		p.passes.push_back(pass);
		return true;
	}
	std::ifstream f(path.c_str());
	if (!f)
	{
		err = tr_fmt("cannot open %s", path.c_str());
		return false;
	}
	std::vector<std::pair<std::string, std::string>> keys;
	std::string line;
	while (std::getline(f, line))
	{
		std::string s = trim(line);
		if (s.compare(0, 10, "#reference") == 0)
		{
			std::string ref = unquote(s.substr(10));
			if (!read_preset(join(dir, ref), p, err, depth + 1))
				return false;
			continue;
		}
		if (s.empty() || s[0] == '#' || s.compare(0, 2, "//") == 0)
			continue;
		size_t eq = s.find('=');
		if (eq == std::string::npos)
			continue;
		keys.push_back(std::make_pair(trim(s.substr(0, eq)), unquote(s.substr(eq + 1))));
	}
	std::map<std::string, std::string> k;
	for (auto &kv : keys)
		k[kv.first] = kv.second;
	if (k.count("shaders"))
	{
		// 25.12: a broken count (negative, huge) is an error, not a crash (the list of a size_t of -1)
		int n = atoi(k["shaders"].c_str());
		if (n < 1 || n > 1024)
		{
			err = path + ": shaders = " + k["shaders"];
			return false;
		}
		p.passes.assign((size_t) n, std::map<std::string, std::string>());
	}
	std::vector<std::string> tex_names;
	if (k.count("textures"))
	{
		std::stringstream ss(k["textures"]);
		std::string t;
		while (std::getline(ss, t, ';'))
			if (!trim(t).empty())
				tex_names.push_back(trim(t));
	}
	for (const std::string &t : tex_names)
	{
		if (std::find(p.texture_names.begin(), p.texture_names.end(), t) == p.texture_names.end())
			p.texture_names.push_back(t);
		if (k.count(t))
			p.textures[t][""] = join(dir, k[t]);
	}
	for (auto &kv : keys)
	{
		const std::string &key = kv.first, &v = kv.second;
		std::string base;
		int index;
		if (key == "shaders" || key == "textures" || key == "parameters" || key == "feedback_pass")
			continue;
		if (pass_key(key, base, index))
		{
			if (index >= 0 && index < (int) p.passes.size())
				p.passes[index][base] = base == "shader" ? join(dir, v) : v;
			continue;
		}
		bool texture = false;
		for (const std::string &t : p.texture_names)
		{
			if (key == t)
			{
				p.textures[t][""] = join(dir, v);
				texture = true;
			}
			for (int i = 0; TEXTURE_SUFFIXES[i]; i++)
				if (key == t + TEXTURE_SUFFIXES[i])
				{
					p.textures[t][TEXTURE_SUFFIXES[i]] = v;
					texture = true;
				}
		}
		if (!texture)
			p.values.push_back(std::make_pair(key, v));
	}
	for (size_t i = 0; i < p.passes.size(); i++)
		if (!p.passes[i].count("shader"))
		{
			err = path + ": no shader" + std::to_string(i);
			return false;
		}
	// 25.12: a texture named in "textures" without its file: an error (build_preset read it with at(): an
	// exception nobody catches, gens-fltk ended)
	// (the top preset only: one it references may leave the file to the preset that references it)
	for (const std::string &t : p.texture_names)
		if (depth == 0 && (!p.textures.count(t) || !p.textures[t].count("")))
		{
			err = path + ": no file for the texture " + t;
			return false;
		}
	return true;
}

// ---------------------------------------------------------------------------------------------------
// joining the chain into one preset (in a folder of temporary files)

// <TEMP>/gens64-<pid>/shaders/ (host_temp.cpp: removed at the exit, or at the next start after a crash)
static std::string temp_dir(void)
{
	static std::string d;
	if (d.empty())
		d = Host_Temp_Dir("shaders");
	return d;
}

// a pass of a later preset: PassOutputN / PassFeedbackN + offset, #include paths absolute
static std::string renumbered_copy(const std::string &shader, int offset, int pass, std::string &err)
{
	std::ifstream f(shader.c_str(), std::ios::binary);
	if (!f)
	{
		err = tr_fmt("cannot open %s", shader.c_str());
		return "";
	}
	std::stringstream ss;
	ss << f.rdbuf();
	std::string src = ss.str(), out;
	static const std::regex re("(Pass(Output|Feedback))([0-9]+)|(#include[ \\t]*\")([^\"]+)\"");
	std::string dir = dir_of(join("", shader));
	auto it = std::sregex_iterator(src.begin(), src.end(), re);
	size_t last = 0;
	for (; it != std::sregex_iterator(); ++it)
	{
		const std::smatch &m = *it;
		out.append(src, last, m.position() - last);
		if (m[1].matched)
			out += m[1].str() + std::to_string(atoi(m[3].str().c_str()) + offset);
		else
			out += m[4].str() + join(dir, m[5].str()) + "\"";
		last = m.position() + m.length();
	}
	out.append(src, last, std::string::npos);
	std::string name = temp_dir() + "pass" + std::to_string(pass) + ".slang";
	std::ofstream o(name.c_str(), std::ios::binary);
	o << out;
	return name;
}

static std::string build_preset(std::string &err)
{
	std::vector<Preset> presets;
	for (const Shader_Entry &e : chain)
	{
		if (!e.on)
			continue;
		Preset p;
		if (!read_preset(e.path, p, err))
			return "";
		presets.push_back(p);
	}
	std::ostringstream o;
	int total = 0;
	for (const Preset &p : presets)
		total += (int) p.passes.size();
	o << "shaders = " << total << "\n";
	int g = 0;
	std::vector<std::string> tex_names;
	std::map<std::string, std::string> values;
	std::vector<std::string> value_order;
	for (const Preset &p : presets)
	{
		int offset = g;
		for (const auto &pass : p.passes)
		{
			std::string shader = pass.at("shader");
			if (offset > 0)
			{
				shader = renumbered_copy(shader, offset, g, err);
				if (shader.empty())
					return "";
			}
			o << "shader" << g << " = \"" << shader << "\"\n";
			for (const auto &kv : pass)
				if (kv.first != "shader")
					o << kv.first << g << " = \"" << kv.second << "\"\n";
			g++;
		}
		for (const std::string &t : p.texture_names)
			if (std::find(tex_names.begin(), tex_names.end(), t) == tex_names.end())
			{
				tex_names.push_back(t);
				for (const auto &kv : p.textures.at(t))
					o << t << kv.first << " = \"" << kv.second << "\"\n";
			}
		for (const auto &kv : p.values)
		{
			if (!values.count(kv.first))
				value_order.push_back(kv.first);
			values[kv.first] = kv.second;
		}
	}
	if (!tex_names.empty())
	{
		o << "textures = \"";
		for (size_t i = 0; i < tex_names.size(); i++)
			o << (i ? ";" : "") << tex_names[i];
		o << "\"\n";
	}
	for (const std::string &k : value_order)
		o << k << " = \"" << values[k] << "\"\n";
	std::string name = temp_dir() + "chain.slangp";
	std::ofstream f(name.c_str(), std::ios::binary);
	f << o.str();
	chain_passes = total;
	return name;
}

// ---------------------------------------------------------------------------------------------------
// the filter chain in the OpenGL context of the picture (fltk_video.cpp)

static void free_chain(void)
{
	if (gl_chain)
		lib.gl_filter_chain_free(&gl_chain);
	gl_chain = NULL;
}

static bool create_chain(void)
{
	chain_dirty = false;
	free_chain();
	params.clear();
	if (!any_on() || !load_library())
		return false;
	std::string err;
	std::string file = build_preset(err);
	if (file.empty())
	{
		chain_error = err;
		dialog_update();
		return false;
	}
	libra_shader_preset_t preset = NULL;
	libra_preset_opt_t popt;
	memset(&popt, 0, sizeof(popt));
	popt.version = LIBRASHADER_CURRENT_VERSION;
	libra_error_t e = lib.preset_create_with_options(file.c_str(), NULL, &popt, &preset);
	if (e)
	{
		chain_error = error_text(e);
		dialog_update();
		return false;
	}
	libra_preset_param_list_t list;
	memset(&list, 0, sizeof(list));
	if (!lib.preset_get_runtime_params(&preset, &list) && list.parameters)
	{
		for (uint64_t i = 0; i < list.length; i++)
		{
			const libra_preset_param_t &q = list.parameters[i];
			Shader_Param sp;
			sp.name = q.name ? q.name : "";
			sp.desc = q.description ? q.description : sp.name;
			sp.initial = q.initial;
			sp.minimum = q.minimum;
			sp.maximum = q.maximum;
			sp.step = q.step;
			float v = q.initial;
			lib.preset_get_param(&preset, q.name, &v);
			sp.value = v;
			auto it = param_values.find(sp.name);
			if (it != param_values.end())
			{
				sp.value = it->second;
				lib.preset_set_param(&preset, q.name, it->second);
			}
			params.push_back(sp);
		}
		lib.preset_free_runtime_params(list);
	}
	const char *version = (const char *) glGetString(GL_VERSION);
	int major = 0, minor = 0;
	if (version)
		sscanf(version, "%d.%d", &major, &minor);
	filter_chain_gl_opt_t opt;
	memset(&opt, 0, sizeof(opt));
	opt.version = LIBRASHADER_CURRENT_VERSION;
	opt.glsl_version = 330;
	opt.use_dsa = major * 10 + minor >= 45;	// the shader cache needs it
	e = lib.gl_filter_chain_create(&preset, gl_loader, &opt, &gl_chain);
	if (preset)	// taken by the chain (null); libra_preset_free panics on null in 0.12.1
		lib.preset_free(&preset);
	if (e)
	{
		chain_error = error_text(e);
		gl_chain = NULL;
		dialog_update();
		return false;
	}
	dialog_update();
	return true;
}

// src: the frame (w x h, the first line at the bottom, as OpenGL); out: a texture of the size of the
// picture on the screen. false: no shaders (none, or an error: shown in the Shaders window)
bool Shaders_Frame(unsigned src, int sw, int sh, unsigned out, int ow, int oh, unsigned frame, double fps)
{
	if (!any_on() || !load_library())
		return false;
	if (chain_dirty)
	{
		if (!create_chain())
		{
			if (!chain_error.empty())
				Gui_Info(("Shaders: " + chain_error).substr(0, 200).c_str(), 3000, false);
			return false;
		}
	}
	if (!gl_chain)
		return false;
	libra_image_gl_t in = { src, GL_RGBA8, (uint32_t) sw, (uint32_t) sh };
	libra_image_gl_t to = { out, GL_RGBA8, (uint32_t) ow, (uint32_t) oh };
	libra_viewport_t vp = { 0, 0, (uint32_t) ow, (uint32_t) oh };
	frame_gl_opt_t fo;
	memset(&fo, 0, sizeof(fo));
	fo.version = LIBRASHADER_CURRENT_VERSION;
	fo.frame_direction = 1;
	fo.total_subframes = 1;
	fo.current_subframe = 1;
	fo.frames_per_second = (float) fps;
	libra_error_t e = lib.gl_filter_chain_frame(&gl_chain, frame, in, to, &vp, NULL, &fo);
	if (e)
	{
		chain_error = error_text(e);
		free_chain();
		dialog_update();
		return false;
	}
	return true;
}

// ---------------------------------------------------------------------------------------------------
// the presets of the shader folder (Prev / Next Render)

static void scan(const std::string &dir, const std::string &rel, std::vector<std::string> &out, int depth)
{
	if (depth > 6)
		return;
	dirent **list = NULL;
	int n = fl_filename_list((dir + rel).c_str(), &list, fl_casealphasort);
	for (int i = 0; i < n; i++)
	{
		std::string name = list[i]->d_name;
		if (name == "./" || name == "../" || name == "." || name == "..")
			continue;
		if (!name.empty() && (name.back() == '/' || name.back() == '\\'))
			scan(dir, rel + name, out, depth + 1);
		else if (name.size() > 7 && name.substr(name.size() - 7) == ".slangp")
			out.push_back(rel + name);
	}
	fl_filename_free_list(&list, n);
}

// the presets of the built-in folder, then of the user's (full paths)
static std::vector<std::string> library(void)
{
	std::vector<std::string> out, rel;
	std::string builtin = Shader_Builtin_Folder(), user = Shader_Folder();
	scan(builtin, "", rel, 0);
	for (const std::string &r : rel)
		out.push_back(builtin + r);
	if (user != builtin)
	{
		rel.clear();
		scan(user, "", rel, 0);
		for (const std::string &r : rel)
			out.push_back(user + r);
	}
	return out;
}

static bool under(const std::string &path, const std::string &folder, std::string *rest)
{
	std::string p = path, f = folder;
	std::replace(p.begin(), p.end(), '\\', '/');
	std::replace(f.begin(), f.end(), '\\', '/');
	if (f.empty() || p.compare(0, f.size(), f) != 0)
		return false;
	if (rest)
		*rest = p.substr(f.size());
	return true;
}

static std::string short_name(const std::string &path)
{
	std::string rest;
	if (under(path, Shader_Folder(), &rest) || under(path, Shader_Builtin_Folder(), &rest))
		return rest;
	size_t s = path.find_last_of("/\\");
	return s == std::string::npos ? path : path.substr(s + 1);
}

// gens.cfg: "builtin:crt/crt-lottes.slangp" / "user:my/x.slangp" (the chain survives a move or an update
// of the program), other presets with their full path
static std::string encode_preset(const std::string &path)
{
	std::string rest;
	if (Shader_Dir[0] && under(path, Shader_Folder(), &rest))
		return "user:" + rest;
	if (under(path, Shader_Builtin_Folder(), &rest))
		return "builtin:" + rest;
	return path;
}

static std::string decode_preset(const std::string &v)
{
	if (v.compare(0, 8, "builtin:") == 0)
		return Shader_Builtin_Folder() + v.substr(8);
	if (v.compare(0, 5, "user:") == 0)
		return Shader_Folder() + v.substr(5);
	return v;
}

void Gui_Shader_Step(int dir)
{
	if (!load_library())
	{
		Gui_Info(("Shaders: " + lib_why).c_str(), 3000, false);
		return;
	}
	std::vector<std::string> lib_list = library();
	if (lib_list.empty())
	{
		Gui_Info(tr_fmt("No shader presets in %s", Shader_Builtin_Folder().c_str()).c_str(), 2000, false);
		return;
	}
	int cur = -1;
	if (!chain.empty())
	{
		for (size_t i = 0; i < lib_list.size(); i++)
			if (lib_list[i] == chain.back().path)
				cur = (int) i;
	}
	int n = (int) lib_list.size();
	// -1: no preset at the end of the chain; the steps go round through it
	int next = cur + dir;
	if (next >= n)
		next = -1;
	else if (next < -1)
		next = n - 1;
	// the step slot is the last preset when it is on (an inactive one stays: the default list)
	if (cur >= 0 && chain.back().on)
		chain.pop_back();
	if (next >= 0)
		chain.push_back({ lib_list[next], true });
	Shaders_Changed();
	dialog_update();
	Gui_Info(next >= 0 ? tr_fmt("Shader: %s", short_name(lib_list[next]).c_str()).c_str() : tr("Shader: none"), 1500, false);
	Gui_Update_Menu();
}

// ---------------------------------------------------------------------------------------------------
// the config: [FLTK] Shaders path; [Shaders] Count, Preset1.., On1.., Parameters, Parameter1 = name=value ..

void Shaders_Load_Config(void)
{
	Ini_Get_String("FLTK", "Shaders path", "", Shader_Dir, sizeof(Shader_Dir));
	{
		char d[2048];
		Ini_Get_String("Shaders", "Add Folder", "", d, sizeof(d));	// 28.12
		add_dir = d;
	}
	chain.clear();
	int n = Ini_Get_Int("Shaders", "Count", -1);
	if (n < 0)
	{	// no [Shaders] yet: the presets of the folder worth a try, all off. Clear writes Count=0: the
		// list stays empty then. The order is the one of a chain: the source pixels first (NTSC, edge
		// smoothing), then what is made for the size of the screen (scaling, scanlines, CRT)
		static const char *const defaults[] = {
			"ntsc/ntsc-adaptive.slangp",
			"edge-smoothing/xbrz/4xbrz-linear.slangp",
			"edge-smoothing/hqx/hq4x.slangp",
			"edge-smoothing/scalenx/scale3x.slangp",
			"edge-smoothing/scalenx/epx.slangp",
			"edge-smoothing/eagle/super-2xsai.slangp",
			"interpolation/lanczos2.slangp",
			"scanlines/scanline.slangp",
			"crt/crt-easymode.slangp",
			"crt/crt-lottes.slangp",
		};
		for (const char *d : defaults)
		{
			std::string p = Shader_Builtin_Folder() + d;
			if (fl_access(p.c_str(), 0) == 0)
				chain.push_back({ p, false });
		}
	}
	for (int i = 1; i <= n && i <= 64; i++)
	{
		char key[32], path[1024];
		snprintf(key, sizeof(key), "Preset%d", i);
		Ini_Get_String("Shaders", key, "", path, sizeof(path));
		snprintf(key, sizeof(key), "On%d", i);
		if (path[0])
			chain.push_back({ decode_preset(path), Ini_Get_Int("Shaders", key, 1) != 0 });
	}
	// the keys of gens.cfg are read without case: the names of the parameters are in the values
	param_values.clear();
	n = Ini_Get_Int("Shaders", "Parameters", 0);
	for (int i = 1; i <= n && i <= 4096; i++)
	{
		char key[32], kv[512];
		snprintf(key, sizeof(key), "Parameter%d", i);
		Ini_Get_String("Shaders", key, "", kv, sizeof(kv));
		char *eq = strchr(kv, '=');
		if (eq && eq != kv)
		{
			*eq = 0;
			param_values[trim(kv)] = (float) atof(eq + 1);
		}
	}
	Shaders_Changed();
}

void Shaders_Save_Config(void (*set)(const char *section, const char *key, const char *value))
{
	char v[64], key[32];
	set("FLTK", "Shaders path", Shader_Dir);
	set("Shaders", "Add Folder", add_dir.c_str());	// 28.12
	snprintf(v, sizeof(v), "%d", (int) chain.size());
	set("Shaders", "Count", v);
	for (size_t i = 0; i < chain.size(); i++)
	{
		snprintf(key, sizeof(key), "Preset%d", (int) i + 1);
		set("Shaders", key, encode_preset(chain[i].path).c_str());
		snprintf(key, sizeof(key), "On%d", (int) i + 1);
		set("Shaders", key, chain[i].on ? "1" : "0");
	}
	snprintf(v, sizeof(v), "%d", (int) param_values.size());
	set("Shaders", "Parameters", v);
	int i = 1;
	for (auto &kv : param_values)
	{
		char line[512];
		snprintf(key, sizeof(key), "Parameter%d", i++);
		snprintf(line, sizeof(line), "%s=%g", kv.first.c_str(), kv.second);
		set("Shaders", key, line);
	}
}

// ---------------------------------------------------------------------------------------------------
// Graphics > Shaders: the chain (switch on / off, add, remove, move) and the parameters; not modal,
// every change is seen at once

static Fl_Double_Window *dlg;
static Fl_Box *dlg_status;
static Fl_Scroll *dlg_params;
static bool dlg_params_stale = true;
static void dialog_toggle(int line);
static void make_active(int i);
// the active preset (the last one clicked; its parameters are shown, on or off): an index of chain
static int active_preset = -1;

// the chain list: a click on the check box switches the preset on / off, a click on the name selects
// it (Ctrl, Shift: several) for Remove and the arrows; Space switches the selected ones
class Chain_Browser : public Fl_Multi_Browser
{
public:
	Chain_Browser(int X, int Y, int W, int H) : Fl_Multi_Browser(X, Y, W, H) {}
	int check_size(void) const { return textsize() - 2; }
protected:
	int item_width(void *item) const FL_OVERRIDE { return Fl_Multi_Browser::item_width(item) + check_size() + 8; }
	void item_draw(void *item, int X, int Y, int W, int H) const FL_OVERRIDE
	{
		int line = lineno(item), cs = check_size();
		bool on = line >= 1 && line <= (int) chain.size() && chain[line - 1].on;
		Fl_Color col = active_r() ? textcolor() : fl_inactive(textcolor());
		if (item_selected(item))
			col = fl_contrast(col, selection_color());
		if (line - 1 == active_preset)	// the active one: a frame inside the line (FLTK's dotted focus box is on its edge)
		{
			fl_color(item_selected(item) ? col : fl_color_average(selection_color(), FL_WHITE, 0.6f));
			fl_rect(X + 1, Y + 1, W - 2, H - 2);
			fl_rect(X + 2, Y + 2, W - 4, H - 4);
		}
		int cx = X + 3, cy = Y + (H - cs) / 2;
		fl_color(col);
		fl_loop(cx, cy, cx, cy + cs, cx + cs, cy + cs, cx + cs, cy);
		if (on)
			fl_draw_check(Fl_Rect(cx + 1, cy + 1, cs - 1, cs - 1), col);
		Fl_Multi_Browser::item_draw(item, X + cs + 6, Y, W - cs - 6, H);
	}
	int handle(int e) FL_OVERRIDE
	{
		if (e == FL_PUSH && Fl::event_button() == FL_LEFT_MOUSE)
		{
			int X, Y, W, H;
			bbox(X, Y, W, H);
			void *item = Fl::event_inside(X, Y, W, H) ? find_item(Fl::event_y()) : NULL;
			int bx = X - hposition();
			if (item && Fl::event_x() >= bx && Fl::event_x() < bx + check_size() + 6)
			{
				take_focus();
				dialog_toggle(lineno(item));
				return 1;
			}
		}
		if (e == FL_KEYBOARD && Fl::event_key() == ' ' && !(Fl::event_state() & (FL_CTRL | FL_ALT)))
		{
			for (int i = 1; i <= size(); i++)
				if (selected(i))
					dialog_toggle(-i);
			dialog_toggle(0);
			return 1;
		}
		int r = Fl_Multi_Browser::handle(e);
		// a click on a name or a move with the keys: that line is the active one
		if ((e == FL_PUSH || e == FL_KEYBOARD) && r && value() >= 1 && value() - 1 != active_preset)
			make_active(value() - 1);
		return r;
	}
};
static Chain_Browser *dlg_list;

// the selection survives the refills of the list (by entry, the entries move)
static std::vector<bool> selection(void)
{
	std::vector<bool> sel(chain.size(), false);
	for (int i = 1; i <= dlg_list->size() && i <= (int) chain.size(); i++)
		sel[i - 1] = dlg_list->selected(i) != 0;
	return sel;
}

static std::vector<bool> keep_selection;

static void fill_list(void)
{
	int top = dlg_list->topline();
	dlg_list->clear();
	for (size_t i = 0; i < chain.size(); i++)
	{
		dlg_list->add(short_name(chain[i].path).c_str());
		if (i < keep_selection.size() && keep_selection[i])
			dlg_list->select((int) i + 1, 1);
	}
	keep_selection.clear();
	if (top > 1 && top <= dlg_list->size())
		dlg_list->topline(top);
}

// the parameters of the active preset, read from its file (without OpenGL: it may be off), with the
// values set by the user over them
static std::vector<Shader_Param> view_params;
static std::string view_path;	// whose they are ("" none)

static void read_params(const std::string &path, std::vector<Shader_Param> &out)
{
	out.clear();
	if (path.empty() || !load_library())
		return;
	std::string file = path;
	if (file.size() > 6 && file.substr(file.size() - 6) == ".slang")
	{	// a single pass: a preset of one shader round it
		file = temp_dir() + "view.slangp";
		FILE *f = fl_fopen(file.c_str(), "wb");
		if (!f)
			return;
		fprintf(f, "shaders = 1\nshader0 = \"%s\"\n", path.c_str());
		fclose(f);
	}
	libra_shader_preset_t preset = NULL;
	libra_preset_opt_t popt;
	memset(&popt, 0, sizeof(popt));
	popt.version = LIBRASHADER_CURRENT_VERSION;
	if (lib.preset_create_with_options(file.c_str(), NULL, &popt, &preset) || !preset)
		return;
	libra_preset_param_list_t list;
	memset(&list, 0, sizeof(list));
	if (!lib.preset_get_runtime_params(&preset, &list) && list.parameters)
	{
		for (uint64_t i = 0; i < list.length; i++)
		{
			const libra_preset_param_t &q = list.parameters[i];
			Shader_Param sp;
			sp.name = q.name ? q.name : "";
			sp.desc = q.description ? q.description : sp.name;
			sp.minimum = q.minimum;
			sp.maximum = q.maximum;
			sp.step = q.step;
			float v = q.initial;
			lib.preset_get_param(&preset, q.name, &v);
			sp.initial = v;	// Default values: the value of the preset
			auto it = param_values.find(sp.name);
			sp.value = it != param_values.end() ? it->second : v;
			out.push_back(sp);
		}
		lib.preset_free_runtime_params(list);
	}
	lib.preset_free(&preset);
}

static void cb_param(Fl_Widget *w, void *v)
{
	size_t i = (size_t) (intptr_t) v;
	if (i >= view_params.size())
		return;
	Fl_Value_Slider *s = (Fl_Value_Slider *) w;
	Shader_Param &p = view_params[i];
	p.value = (float) s->value();
	param_values[p.name] = p.value;
	for (Shader_Param &q : params)	// the chain has it when the preset is on (by name: all of that name)
		if (q.name == p.name)
			q.value = p.value;
	if (gl_chain)
		lib.gl_filter_chain_set_param(&gl_chain, p.name.c_str(), p.value);
	Gui_Redraw_Screen();
}

// a line without a value: a heading ("[ CRT MASK OPTIONS ]", "-----") or a note of the author
// ("INFO --> A&F Values: ..."): headings bold, notes in plain text over as many lines as they need
static bool is_heading(const std::string &d)
{
	if (d.empty() || (d[0] == '[' && d.find(']') != std::string::npos))
		return true;
	for (char c : d)
		if (c != '-' && c != '=' && c != '_' && c != '*' && c != ' ' && c != '#' && c != ':')
			return false;
	return true;
}

static void fill_params(bool force = false)
{
	std::string path = active_preset >= 0 && active_preset < (int) chain.size() ? chain[active_preset].path : "";
	if (!force && path == view_path && !dlg_params_stale)
		return;
	if (path != view_path || force || dlg_params_stale)
		read_params(path, view_params);
	view_path = path;
	dlg_params->clear();
	dlg_params->begin();
	int x = dlg_params->x() + 4, y = dlg_params->y() + 4, w = dlg_params->w() - 24;
	if (path.empty())
	{
		Fl_Box *l = new Fl_Box(x, y, w, 40, tr("Click a shader in the chain to see its parameters."));
		l->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_WRAP | FL_ALIGN_TOP);
		l->labelsize(12);
	}
	else
	{
		Fl_Box *t = new Fl_Box(x, y, w, 20);
		t->copy_label(short_name(path).c_str());
		t->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_CLIP);
		t->labelfont(FL_HELVETICA_BOLD);
		t->labelsize(13);
		y += 24;
		if (view_params.empty())
		{
			Fl_Box *l = new Fl_Box(x, y, w, 20, tr("No parameters."));
			l->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
			l->labelsize(12);
		}
	}
	for (size_t i = 0; i < view_params.size(); i++)
	{
		const Shader_Param &p = view_params[i];
		std::string desc = trim(p.desc);
		if (p.minimum >= p.maximum || (!desc.empty() && desc[0] == '[' && desc.find(']') != std::string::npos))
		{
			Fl_Box *l = new Fl_Box(x, y, w, 18);
			l->copy_label(desc.c_str());
			l->labelsize(12);
			if (is_heading(desc))
			{
				l->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_CLIP);
				l->labelfont(FL_HELVETICA_BOLD);
				y += 22;
			}
			else
			{	// a note: wrapped, as tall as it needs
				int mw = w - 6, mh = 0;
				fl_font(FL_HELVETICA, 12);
				fl_measure(desc.c_str(), mw, mh, 0);
				if (mh < 18)
					mh = 18;
				l->size(w, mh + 2);
				l->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_WRAP | FL_ALIGN_TOP);
				y += mh + 6;
			}
			continue;
		}
		Fl_Box *l = new Fl_Box(x, y, w, 18);
		l->copy_label(desc.c_str());
		l->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_CLIP);
		l->labelsize(12);
		Fl_Value_Slider *s = new Fl_Value_Slider(x, y + 18, w, 20);
		s->type(FL_HOR_NICE_SLIDER);
		s->bounds(p.minimum, p.maximum);
		// the digits of the step (0.05 -> 2): the value box shows them all
		float st = p.step > 0 ? p.step : 0.01f;
		int digits = 0;
		for (double t = st; digits < 4 && fabs(t - floor(t + 0.5)) > 1e-4; t *= 10)
			digits++;
		s->precision(digits);
		s->value(p.value);
		s->textsize(11);
		s->value_width(58);
		s->callback(cb_param, (void *) (intptr_t) i);
		s->tooltip(p.name.c_str());
		y += 44;
	}
	dlg_params->end();
	dlg_params->scroll_to(0, 0);
	dlg_params->redraw();
	dlg_params_stale = false;
}

static void make_active(int i)
{
	active_preset = i;
	if (dlg_list)
		dlg_list->redraw();
	fill_params();
}

static void dialog_update(void)
{
	if (!dlg)
		return;
	if (keep_selection.empty())
		keep_selection = selection();
	fill_list();
	std::string status;
	if (!load_library())
		status = tr_fmt("No shaders: %s.", lib_why.c_str());
	else if (!chain_error.empty())
		status = tr_fmt("Error: %s", chain_error.c_str());
	else if (!any_on())
		status = tr("No shaders on.");
	else if (chain_dirty)
		status = "...";
	else
		status = tr_fmt("%d passes, %d parameters", (int) chain_passes, (int) params.size());
	dlg_status->copy_label(status.c_str());
	if (active_preset >= (int) chain.size())
		active_preset = -1;
	fill_params();
	dlg->redraw();
}

// line > 0: switch that preset; line < 0: switch it without the update; 0: the update after those
static void dialog_toggle(int line)
{
	int i = line < 0 ? -line : line;
	if (i >= 1 && i <= (int) chain.size())
		chain[i - 1].on = !chain[i - 1].on;
	if (line < 0)
		return;
	Shaders_Changed();
	dialog_update();
}

// 25.12: "+" (Add) and "-" (Remove) drawn with lines (not every font has the signs; as Clear_Button of
// fltk_options.cpp)
class Sign_Button : public Fl_Button
{
	bool plus;
public:
	Sign_Button(int x, int y, int w, int h, bool p) : Fl_Button(x, y, w, h), plus(p) {}
	void draw() override
	{
		Fl_Button::draw();
		int c = h() < w() ? h() : w(), r = c / 4;
		int cx = x() + w() / 2, cy = y() + h() / 2;
		fl_color(active_r() ? labelcolor() : fl_inactive(labelcolor()));
		fl_line_style(FL_SOLID, 2);
		fl_line(cx - r, cy, cx + r, cy);
		if (plus)
			fl_line(cx, cy - r, cx, cy + r);
		fl_line_style(0);
	}
};

// 28.12: is there a preset (.slangp / .slang) in the folder or its subfolders (a few levels)?
static bool has_presets(const std::string &dir, int depth = 3)
{
	dirent **list;
	int n = fl_filename_list(dir.c_str(), &list, fl_casealphasort);
	if (n < 0)
		return false;
	bool found = false;
	for (int i = 0; i < n; i++)
	{
		std::string name = list[i]->d_name;
		if (!found && name != "./" && name != "../" && name != "." && name != "..")
		{
			if (!name.empty() && name.back() == '/')
				found = depth > 0 && has_presets(dir + name, depth - 1);
			else
				found = fl_filename_match(name.c_str(), "*.{slangp,slang}") != 0;
		}
	}
	fl_filename_free_list(&list, n);
	return found;
}


// 28.12: Add opens the folder of the last presets added; the first time the user's folder if it has presets,
// else the built-in one (a new gens.cfg's own folder, data/shaders, is empty for nearly everyone)
static std::string add_start_dir(void)
{
	if (!add_dir.empty() && is_dir(add_dir))
		return add_dir;
	if (Shader_Dir[0] && is_dir(Shader_Folder()) && has_presets(Shader_Folder()))
		return Shader_Folder();
	return Shader_Builtin_Folder();
}

static void cb_add(Fl_Widget *, void *)
{
	Fl_Native_File_Chooser fc;
	fc.title(tr("Add a shader preset"));
	fc.type(Fl_Native_File_Chooser::BROWSE_MULTI_FILE);
	fc.filter(tr_filter("Shader presets\t*.{slangp,slang}\nAll files\t*").c_str());
	Gui_Chooser_Start(fc, add_start_dir().c_str(), NULL);
	if (fc.show() != 0)
		return;
	for (int i = 0; i < fc.count(); i++)
		chain.push_back({ join("", fc.filename(i)), true });
	if (fc.count() > 0)
	{
		std::string f = fc.filename(0);
		size_t sl = f.find_last_of("/\\");
		if (sl != std::string::npos)
			add_dir = f.substr(0, sl + 1);
	}
	Shaders_Changed();
	dialog_update();
}

static void cb_remove(Fl_Widget *, void *)
{
	std::vector<bool> sel = selection();
	std::vector<Shader_Entry> left;
	for (size_t i = 0; i < chain.size(); i++)
		if (!sel[i])
			left.push_back(chain[i]);
	if (left.size() == chain.size())
		return;
	int new_active = -1;
	for (int i = 0, k = 0; i < (int) chain.size(); i++)
		if (!sel[i])
		{
			if (i == active_preset)
				new_active = k;
			k++;
		}
	active_preset = new_active;
	chain.swap(left);
	keep_selection.assign(chain.size(), false);
	Shaders_Changed();
	dialog_update();
}

// the selected presets move together, one place up or down; nothing moves at the edge
static void cb_move(Fl_Widget *, void *v)
{
	int d = (int) (intptr_t) v, n = (int) chain.size();
	std::vector<bool> sel = selection();
	bool any = false;
	for (int i = 0; i < n; i++)
		if (sel[i])
		{
			any = true;
			if ((d < 0 && i == 0) || (d > 0 && i == n - 1))
				return;
		}
	if (!any)
		return;
	for (int k = 0; k < n; k++)
	{
		int i = d < 0 ? k : n - 1 - k;
		if (sel[i])
		{
			std::swap(chain[i], chain[i + d]);
			bool t = sel[i]; sel[i] = sel[i + d]; sel[i + d] = t;
			if (active_preset == i)
				active_preset = i + d;
			else if (active_preset == i + d)
				active_preset = i;
		}
	}
	keep_selection = sel;
	Shaders_Changed();
	dialog_update();
	for (int i = 0; i < n; i++)
		if (sel[i])
		{
			dlg_list->make_visible(i + 1);
			break;
		}
}

static void cb_clear(Fl_Widget *, void *)
{
	chain.clear();
	keep_selection.clear();
	active_preset = -1;
	Shaders_Changed();
	dialog_update();
}

// Default values: of the active preset (the values of its file)
static void cb_reset_params(Fl_Widget *, void *)
{
	for (Shader_Param &p : view_params)
	{
		param_values.erase(p.name);
		p.value = p.initial;
		for (Shader_Param &q : params)
			if (q.name == p.name)
				q.value = p.initial;
		if (gl_chain)
			lib.gl_filter_chain_set_param(&gl_chain, p.name.c_str(), p.initial);
	}
	fill_params(true);
	Gui_Redraw_Screen();
}

static void cb_close(Fl_Widget *, void *) { dlg->hide(); }

// the chain is made in the next draw of the picture; the window shows it then
static void poll_dialog(void *)
{
	if (!dlg || !dlg->shown())
		return;
	static bool was_dirty = false;
	if (was_dirty && !chain_dirty)
		dialog_update();
	was_dirty = chain_dirty;
	Fl::repeat_timeout(0.25, poll_dialog);
}

void Gui_Shaders(void)
{
	if (!dlg)
	{
		const int W = 640, H = 460;
		dlg = new Fl_Double_Window(W, H, tr("Shaders"));
		Fl_Box *t1 = new Fl_Box(10, 8, 300, 20, tr("Chain (first to last):"));
		t1->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
		dlg_list = new Chain_Browser(10, 30, 300, 300);
		int bx = 10, by = 336;
		// 25.12: Add and Remove are icons, their texts in the tooltips (the Russian texts did not fit); the
		// other buttons keep their places
		Fl_Button *add = new Sign_Button(bx, by, 34, 26, true);
		add->callback(cb_add);
		add->tooltip(tr("Add..."));
		Fl_Button *rem = new Sign_Button(bx + 38, by, 34, 26, false);
		rem->callback(cb_remove);
		rem->tooltip(tr("Remove"));
		(new Fl_Button(bx + 152, by, 34, 26, "@8->"))->callback(cb_move, (void *) (intptr_t) -1);
		(new Fl_Button(bx + 190, by, 34, 26, "@2->"))->callback(cb_move, (void *) (intptr_t) 1);
		Fl_Button *clear = new Fl_Button(bx + 230, by, 70, 26, tr("Clear"));
		clear->callback(cb_clear);
		clear->labelsize(12);	// 28.12: the Russian text fits
		Fl_Box *t2 = new Fl_Box(320, 8, 300, 20, tr("Parameters:"));
		t2->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
		dlg_params = new Fl_Scroll(320, 30, 310, 300);
		dlg_params->box(FL_DOWN_BOX);
		dlg_params->type(Fl_Scroll::VERTICAL);
		dlg_params->end();
		Fl_Button *defaults = new Fl_Button(320, by, 130, 26, tr("Default values"));
		defaults->callback(cb_reset_params);
		defaults->labelsize(12);
		dlg_status = new Fl_Box(10, 372, W - 20, 44);
		dlg_status->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_WRAP | FL_ALIGN_TOP);
		dlg_status->labelsize(12);
		// 25.12: the built-in and the user's folders on two lines; a long path shortened in the middle
		// ("..."), the full paths in the tooltip
		Fl_Box *hint = new Fl_Box(10, 420, W - 120, 30);
		hint->labelsize(11);
		fl_font(hint->labelfont(), hint->labelsize());
		auto fit = [&](const char *fmt, const std::string &path) {
			std::string t = tr_fmt(fmt, path.c_str());
			if (fl_width(t.c_str()) <= hint->w() - 4)
				return t;
			std::string p = path;
			while (p.size() > 8)
			{
				size_t mid = p.size() / 2;
				// cut whole UTF-8 characters: the byte at mid and its continuation bytes
				size_t end = mid + 1;
				while (end < p.size() && ((unsigned char) p[end] & 0xC0) == 0x80)
					end++;
				while (mid > 0 && ((unsigned char) p[mid] & 0xC0) == 0x80)
					mid--;
				p.erase(mid, end - mid);
				size_t h = p.size() / 2;
				t = tr_fmt(fmt, (p.substr(0, h) + "\xE2\x80\xA6" + p.substr(h)).c_str());
				if (fl_width(t.c_str()) <= hint->w() - 4)
					break;
			}
			return t;
		};
		std::string lines = fit("Built-in presets: %s", Shader_Builtin_Folder()), tip = Shader_Builtin_Folder();
		if (Shader_Folder() != Shader_Builtin_Folder())
		{
			lines += "\n" + fit("Your presets: %s", Shader_Folder());
			tip += "\n" + Shader_Folder();
		}
		hint->copy_label(lines.c_str());
		hint->copy_tooltip(tip.c_str());
		hint->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_CLIP);
		(new Fl_Button(W - 100, 424, 90, 26, tr("Close")))->callback(cb_close);
		dlg->callback(cb_close);
		dlg->end();
		dlg->resizable(NULL);
	}
	dialog_update();
	dlg->show();
	Theme_Window_Shown(dlg);
	Fl::remove_timeout(poll_dialog);
	Fl::add_timeout(0.25, poll_dialog);
}
