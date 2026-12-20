# IPLUG2_ROOT can be overridden by CI when iPlug2 is checked out separately.
IPLUG2_ROOT ?= ../../iPlug2

include $(IPLUG2_ROOT)/common-web.mk

SRC += $(PROJECT_ROOT)/IntelliSplit.cpp
SRC += $(PROJECT_ROOT)/IntelliSplitState.cpp
SRC += $(PROJECT_ROOT)/SplitAlgorithm.cpp
SRC += $(PROJECT_ROOT)/SmoothedDynamicSplitAlgorithm.cpp
SRC += $(PROJECT_ROOT)/MidiTrainingCapture.cpp
SRC += $(PROJECT_ROOT)/MidiFeatureExtractor.cpp
SRC += $(PROJECT_ROOT)/MidiTrainingDatasetWorker.cpp
SRC += $(PROJECT_ROOT)/NeuralInferenceWorker.cpp

# WAM_SRC +=

# WAM_CFLAGS +=

WEB_CFLAGS += -DIGRAPHICS_NANOVG -DIGRAPHICS_GLES2

WAM_LDFLAGS += -O3 -s EXPORT_NAME="'ModuleFactory'" -s ASSERTIONS=0
# IPlug2's WAM binary-message bridge reads Module.HEAP8.
WAM_LDFLAGS += -s EXPORTED_RUNTIME_METHODS="['cwrap', 'setValue', 'UTF8ToString', 'HEAPF32', 'HEAP8']"

WEB_LDFLAGS += -O3 -s ASSERTIONS=0

WEB_LDFLAGS += -s EXPORTED_RUNTIME_METHODS="['ccall', 'UTF8ToString', 'HEAPU8']"

WEB_LDFLAGS += $(NANOVG_LDFLAGS)
