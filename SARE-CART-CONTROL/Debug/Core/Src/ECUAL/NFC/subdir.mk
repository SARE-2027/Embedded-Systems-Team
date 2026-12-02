################################################################################
# Automatically-generated file. Do not edit!
# Toolchain: GNU Tools for STM32 (14.3.rel1)
################################################################################

# Add inputs and outputs from these tool invocations to the build variables 
C_SRCS += \
../Core/Src/ECUAL/NFC/nfc.c 

OBJS += \
./Core/Src/ECUAL/NFC/nfc.o 

C_DEPS += \
./Core/Src/ECUAL/NFC/nfc.d 


# Each subdirectory must supply rules for building sources it contributes
Core/Src/ECUAL/NFC/%.o Core/Src/ECUAL/NFC/%.su Core/Src/ECUAL/NFC/%.cyclo: ../Core/Src/ECUAL/NFC/%.c Core/Src/ECUAL/NFC/subdir.mk
	arm-none-eabi-gcc "$<" -mcpu=cortex-m4 -std=gnu11 -g3 -DDEBUG -DUSE_HAL_DRIVER -DSTM32F401xC -c -I../Core/Inc -I../Drivers/STM32F4xx_HAL_Driver/Inc -I../Drivers/STM32F4xx_HAL_Driver/Inc/Legacy -I../Drivers/CMSIS/Device/ST/STM32F4xx/Include -I../Drivers/CMSIS/Include -I../USB_DEVICE/App -I../USB_DEVICE/Target -I../Middlewares/Third_Party/FreeRTOS/Source/include -I../Middlewares/Third_Party/FreeRTOS/Source/CMSIS_RTOS_V2 -I../Middlewares/Third_Party/FreeRTOS/Source/portable/GCC/ARM_CM4F -I../Middlewares/ST/STM32_USB_Device_Library/Core/Inc -I../Middlewares/ST/STM32_USB_Device_Library/Class/CDC/Inc -O0 -ffunction-sections -fdata-sections -Wall -fstack-usage -fcyclomatic-complexity -MMD -MP -MF"$(@:%.o=%.d)" -MT"$@" --specs=nano.specs -mfpu=fpv4-sp-d16 -mfloat-abi=hard -mthumb -o "$@"

clean: clean-Core-2f-Src-2f-ECUAL-2f-NFC

clean-Core-2f-Src-2f-ECUAL-2f-NFC:
	-$(RM) ./Core/Src/ECUAL/NFC/nfc.cyclo ./Core/Src/ECUAL/NFC/nfc.d ./Core/Src/ECUAL/NFC/nfc.o ./Core/Src/ECUAL/NFC/nfc.su

.PHONY: clean-Core-2f-Src-2f-ECUAL-2f-NFC

