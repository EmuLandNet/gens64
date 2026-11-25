// gens64: the emulation settings of gens.cfg (core_config.cpp, core)
#ifndef GENS64_CORE_CONFIG_H
#define GENS64_CORE_CONFIG_H

/* reads the emulation settings of a configuration file (gens.cfg); the interface reads its own */
int Load_Config_Core(const char *Conf_File);

/* the INI reading of GetPrivateProfileInt / GetPrivateProfileString, for the file Ini_Load read */
int Ini_Load(const char *name);
int Ini_Get_Int(const char *section, const char *key, int def);
void Ini_Get_String(const char *section, const char *key, const char *def, char *dst, int size);

#endif
