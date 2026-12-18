# BreadBox out-of-tree build. See ../PROVENANCE.md.
SOURCE_ROOT := $(CORE_DIR)
override CORE_DIR := $(SOURCE_ROOT)/libgambatte/src
include $(SOURCE_ROOT)/Makefile.common

ifeq ($(platform),ctr)
CC := $(DEVKITARM)/bin/arm-none-eabi-gcc
CXX := $(DEVKITARM)/bin/arm-none-eabi-g++
AR := $(DEVKITARM)/bin/arm-none-eabi-ar
ARCH := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mfpu=vfp -mtp=soft -mword-relocations
PLATFORM := -DARM11 -D_3DS -I$(CTRULIB)/include
else
PLATFORM := -fPIC
endif

FLAGS := -O2 -DNDEBUG -ffunction-sections -fdata-sections
DEFINES := -D__LIBRETRO__ -DHAVE_STDINT_H -DHAVE_INTTYPES_H -DVIDEO_RGB565 -DHAVE_NO_LANGEXTRA
C_OBJECTS := $(patsubst $(SOURCE_ROOT)/%.c,%.o,$(abspath $(SOURCES_C)))
CPP_OBJECTS := $(patsubst $(SOURCE_ROOT)/%.cpp,%.o,$(abspath $(SOURCES_CXX)))
OBJECTS := $(CPP_OBJECTS) $(C_OBJECTS)

all: gambatte_libretro.a

gambatte_libretro.a: $(OBJECTS)
	$(AR) rcs $@ $^

$(C_OBJECTS): %.o: $(SOURCE_ROOT)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(ARCH) $(PLATFORM) $(FLAGS) $(DEFINES) $(INCFLAGS) -MMD -MP -c $< -o $@

$(CPP_OBJECTS): %.o: $(SOURCE_ROOT)/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) -std=gnu++20 -fno-exceptions -fno-rtti -fno-use-cxa-atexit -include $(SOURCE_ROOT)/session_prelude.h $(ARCH) $(PLATFORM) $(FLAGS) $(DEFINES) $(INCFLAGS) -MMD -MP -c $< -o $@

-include $(OBJECTS:.o=.d)
