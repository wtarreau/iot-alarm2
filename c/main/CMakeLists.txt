idf_component_register(
	SRCS "app.c" "alarm.c"
	REQUIRES esh espux esp8266 nvs_flash tcpip_adapter)

# -D ALARM_ESH_MIN=1: esh without its file editor and XMODEM transfers
# (sh_config.h only defines what was not given)
if(ALARM_ESH_MIN)
	idf_component_get_property(esh_lib esh COMPONENT_LIB)
	target_compile_definitions(${esh_lib} PRIVATE ESH_EDIT=0 ESH_XMODEM=0)
endif()
