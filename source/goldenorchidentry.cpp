#include "goldenorchidcids.h"
#include "goldenorchidcontroller.h"
#include "goldenorchidprocessor.h"
#include "version.h"

#include "public.sdk/source/main/pluginfactory.h"

BEGIN_FACTORY_DEF (stringCompanyName, stringCompanyWeb, stringCompanyEmail)

    DEF_CLASS2 (INLINE_UID_FROM_FUID (GoldenOrchid::kProcessorUID),
                PClassInfo::kManyInstances,
                kVstAudioEffectClass,
                stringPluginName,
                Vst::kDistributable,
                kGoldenOrchidVST3Category,
                FULL_VERSION_STR,
                kVstVersionString,
                GoldenOrchid::Processor::createInstance)

    DEF_CLASS2 (INLINE_UID_FROM_FUID (GoldenOrchid::kControllerUID),
                PClassInfo::kManyInstances,
                kVstComponentControllerClass,
                stringPluginName " Controller",
                0,
                "",
                FULL_VERSION_STR,
                kVstVersionString,
                GoldenOrchid::Controller::createInstance)

END_FACTORY
