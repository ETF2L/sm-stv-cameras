// Copyright 2026 ETF2L Contributors, davenonymous
//
// SourceMod extension configuration of stvcameras.
#ifndef _INCLUDE_SOURCEMOD_EXTENSION_CONFIG_H_
#define _INCLUDE_SOURCEMOD_EXTENSION_CONFIG_H_

#define SMEXT_CONF_NAME			"SourceTV Cameras"
#define SMEXT_CONF_DESCRIPTION	"Rewrites entities in the frames SourceTV holds back for its delay"
#define SMEXT_CONF_VERSION		"1.1.0"
#define SMEXT_CONF_AUTHOR		"ETF2L Contributors, Dave"
#define SMEXT_CONF_URL			"https://github.com/etf2l/sm-stv-cameras"
#define SMEXT_CONF_LOGTAG		"STVCAMERAS"
#define SMEXT_CONF_LICENSE		"GPL"
#define SMEXT_CONF_DATESTRING	__DATE__

#define SMEXT_LINK(name) SDKExtension *g_pExtensionIface = name;

#define SMEXT_CONF_METAMOD

#define SMEXT_ENABLE_GAMECONF
#define SMEXT_ENABLE_GAMEHELPERS

#endif // _INCLUDE_SOURCEMOD_EXTENSION_CONFIG_H_
