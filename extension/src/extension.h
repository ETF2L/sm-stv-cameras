// Copyright 2026 ETF2L Contributors, Dave
//
// The stvcameras SourceMod extension: lets plugins rewrite entities in the
// frames SourceTV holds back for its delay (see held_frames.h).

#ifndef STVCAMERAS_EXTENSION_H
#define STVCAMERAS_EXTENSION_H

#include "smsdk_ext.h"

#include <convar.h>

#include "held_frames.h"

#include <array>

namespace stvcameras {

class StvCameras : public SDKExtension, public IConCommandBaseAccessor {
public:
	bool RegisterConCommandBase(ConCommandBase *command) override;
	bool SDK_OnMetamodLoad(ISmmAPI *ismm, char *error, size_t maxlen, bool late) override;
	bool SDK_OnLoad(char *error, size_t maxlength, bool late) override;
	void SDK_OnUnload() override;

	HeldFrames &Frames() { return frames_; }

	// How often each rewrite result came out since the extension loaded.
	void Count(RewriteResult result) { counts_[static_cast<size_t>(result)]++; }
	int CountOf(RewriteResult result) const { return counts_[static_cast<size_t>(result)]; }

private:
	HeldFrames frames_;
	IGameConfig *gameConfig_ = nullptr;
	CGlobalVars *globals_ = nullptr;
	IVEngineServer *engine_ = nullptr;
	std::array<int, static_cast<size_t>(RewriteResult::LayoutBroken) + 1> counts_{};
};

extern StvCameras g_StvCameras;

} // namespace stvcameras

#endif // STVCAMERAS_EXTENSION_H
