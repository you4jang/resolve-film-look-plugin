// Speak — OFX bundle entry point (standalone repo).
//
// In the original monorepo Speak was registered as a second plugin inside
// Hush's OpenNR.ofx bundle; in its own repo the bundle carries Speak alone.
// This fork (KeeKee Resolver Film Look) registers it under its own identifier,
// com.keekee.ResolverFilmLook (see SpeakPlugin.cpp). Changing the identifier
// after release would orphan saved projects, so it is fixed from M0 on.
//
// MIT License.

#include "SpeakPlugin.h"

void OFX::Plugin::getPluginIDs(OFX::PluginFactoryArray& p_FactoryArray)
{
    speakofx::registerSpeak(p_FactoryArray);
}
