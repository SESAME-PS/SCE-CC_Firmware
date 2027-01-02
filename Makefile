# The build of the SCE2-CC firmware. It builds CM7 first, then CM4, which contains the CM7 image.
#
#   make -j8          build both cores (Documents_Tools/scripts/build.sh does this, and counts the warnings)
#   make -j8 cm7      build CM7 only
#   make clean        delete all objects and products of this build
#
# A new source file: add one line to CM4/sources.list or CM7/sources.list.
# The objects go to CM?/Build/. The products go to CM?/Release_Combined/, where the flash scripts,
# the launch files and cm7_code.c find them. STM32CubeIDE writes its own makefiles and objects in
# that folder. This build does not use them and does not delete them.
#
# Keep the options equal to the configuration Release_Combined of STM32CubeIDE (.cproject).

# The compiler of STM32CubeIDE. To use one from a different folder: make GCC_BIN=/folder/bin
GCC_VERSION := 14.3.1
GCC_BIN     ?= $(lastword $(sort $(wildcard /opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.14.3.rel1.*/tools/bin)))
GCC         := "$(GCC_BIN)/arm-none-eabi-gcc"

ifeq ($(CORE),)
# ---- Part 1: start the build of each core in its folder CM?/Build ----

.PHONY: all cm7 cm4 clean tools
all: cm4

# The compiler must be the one of the official build: a different version makes a different image.
tools:
	@v=`$(GCC) -dumpversion`; if [ "$$v" != "$(GCC_VERSION)" ]; then \
	  echo "error: GNU Tools for STM32 $(GCC_VERSION) is necessary, found '$$v' in '$(GCC_BIN)'"; exit 1; fi
	@if [ ! -d CM4/Middlewares/Third_Party/datastream/src ]; then \
	  echo "error: the submodule is not there. Run: git submodule update --init"; exit 1; fi

cm7: tools
	@mkdir -p CM7/Build
	@$(MAKE) --no-print-directory -C CM7/Build -f ../../Makefile CORE=CM7

cm4: cm7
	@mkdir -p CM4/Build
	@$(MAKE) --no-print-directory -C CM4/Build -f ../../Makefile CORE=CM4

clean:
	rm -rf CM7/Build CM4/Build
	rm -f CM7/Release_Combined/SCE-CC_Firmware_CM7.* CM4/Release_Combined/SCE-CC_Firmware_CM4.*

else
# ---- Part 2: the build of one core. The working folder is CM?/Build ----
# The CM4 image contains the source paths (__FILE__, for the crash record). All paths below are
# relative, so the image does not depend on the folder of the repository.

NAME := SCE-CC_Firmware_$(CORE)
OUT  := ../Release_Combined
DEFS := -DCM7_BOOT_COMBINED_FLASH -DCORE_$(CORE) -DUSE_HAL_DRIVER -DSTM32H747xx -DUSE_PWR_SMPS_1V8_SUPPLIES_LDO

ifeq ($(CORE),CM7)
CPU      := -mcpu=cortex-m7
FPU      := --specs=nano.specs -mfpu=fpv5-d16 -mfloat-abi=hard -mthumb
LDSCRIPT := ../STM32H747XIHX_FLASH_BANK1.ld
WARN_OPT := -O3 -ffunction-sections -fdata-sections -Wall
INC := ../Core/Inc \
  ../../Drivers/STM32H7xx_HAL_Driver/Inc \
  ../../Drivers/STM32H7xx_HAL_Driver/Inc/Legacy \
  ../../Drivers/CMSIS/Device/ST/STM32H7xx/Include \
  ../../Drivers/CMSIS/Include \
  ../../Common/header \
  ../application/header
else
RTOS     := ../Middlewares/FreeRTOS-LTS/FreeRTOS
CPU      := -mcpu=cortex-m4
FPU      := --specs=nano.specs -mfpu=fpv4-sp-d16 -mfloat-abi=hard -mthumb
LDSCRIPT := ../STM32H747XIHX_FLASH.ld
DEBUG    := -g3 -DDEBUG
WARN_OPT := -Og -ffunction-sections -fdata-sections -Wall -Wmissing-include-dirs -Wswitch-default -Wconversion
LDOPT    := -u _printf_float
INC := ../USB_DEVICE/App \
  ../Middlewares/Third_Party/datastream/include \
  ../USB_DEVICE/Target \
  $(RTOS)/FreeRTOS-Plus-TCP/source/portable/NetworkInterface/STM32Hxx \
  ../Core/Inc \
  ../../Drivers/STM32H7xx_HAL_Driver/Inc \
  ../../Drivers/STM32H7xx_HAL_Driver/Inc/Legacy \
  ../../Middlewares/ST/STM32_USB_Device_Library/Core/Inc \
  ../../Middlewares/ST/STM32_USB_Device_Library/Class/CDC/Inc \
  ../../Drivers/CMSIS/Device/ST/STM32H7xx/Include \
  ../../Drivers/CMSIS/Include \
  $(RTOS)/FreeRTOS-Plus-CLI \
  $(RTOS)/FreeRTOS-Kernel/include \
  $(RTOS)/FreeRTOS-Plus-TCP/source/include \
  ../application/header \
  $(RTOS)/FreeRTOS-Kernel/portable/GCC/ARM_CM4F \
  $(RTOS)/FreeRTOS-Plus-TCP/source/portable/NetworkInterface/include \
  $(RTOS)/FreeRTOS-Plus-TCP/source/portable/Compiler/GCC \
  ../../Common/header \
  $(RTOS)/FreeRTOS_Plus_CLI_Interfaces/include \
  $(RTOS)/FreeRTOS-Plus-TCP/Utilities/include \
  ../FATFS/Target \
  ../FATFS/App \
  ../../Middlewares/Third_Party/FatFs/src
endif

CFLAGS  := $(CPU) -std=gnu11 $(DEBUG) $(DEFS) $(addprefix -I,$(INC)) $(WARN_OPT) -fstack-usage -fcyclomatic-complexity $(FPU)
# The startup files include no header, so they get no -I option.
ASFLAGS := $(CPU) $(DEBUG) -x assembler-with-cpp $(FPU)

# The sources, in the link sequence. The list has paths from the top of the repository.
SRCS     := $(shell cat ../sources.list)
OBJS     := $(addsuffix .o,$(basename $(SRCS)))
PRODUCTS := $(addprefix $(NAME),.elf .bin .hex .map .list)

.PHONY: all
.DELETE_ON_ERROR:
# Copy a product only if it is different. STM32CubeIDE can write the same files in $(OUT).
all: $(PRODUCTS)
	@mkdir -p $(OUT)
	@for f in $(PRODUCTS); do cmp -s $$f $(OUT)/$$f || cp $$f $(OUT)/$$f || exit 1; done

# One rule for each source. $(1) is the line of the list, $(2) is the path from CM?/Build.
define compile_rule
$(basename $(1)).o: $(2) ../../Makefile
	@mkdir -p $$(@D)
	$$(GCC) -c $(if $(filter %.s,$(1)),$$(ASFLAGS),$$(CFLAGS)) -MMD -MP -MF"$$(@:.o=.d)" -MT"$$@" -o "$$@" "$$<"
endef
$(foreach s,$(SRCS),$(eval $(call compile_rule,$(s),$(patsubst ../../$(CORE)/%,../%,../../$(s)))))

$(NAME).elf $(NAME).map &: $(OBJS) $(LDSCRIPT) ../sources.list ../../Makefile
	$(file >objects.list,$(OBJS))
	$(GCC) -o "$(NAME).elf" @objects.list $(CPU) -T"$(LDSCRIPT)" --specs=nosys.specs -Wl,-Map="$(NAME).map" -Wl,--gc-sections -static $(FPU) $(LDOPT) -Wl,--start-group -lc -lm -Wl,--end-group
	"$(GCC_BIN)/arm-none-eabi-size" "$(NAME).elf"

$(NAME).bin: $(NAME).elf
	"$(GCC_BIN)/arm-none-eabi-objcopy" -O binary "$<" "$@"
$(NAME).hex: $(NAME).elf
	"$(GCC_BIN)/arm-none-eabi-objcopy" -O ihex "$<" "$@"
$(NAME).list: $(NAME).elf
	"$(GCC_BIN)/arm-none-eabi-objdump" -h -S "$<" > "$@"

# cm7_code.c reads the CM7 image with .incbin. The compiler does not write that into the .d file.
# gen_compile_commands.py sets CM7_BIN to nothing, so its dry run needs no CM7 build.
CM7_BIN := ../../CM7/Release_Combined/SCE-CC_Firmware_CM7.bin
CM4/application/source/cm7_code.o: $(CM7_BIN)

-include $(OBJS:.o=.d)
endif
