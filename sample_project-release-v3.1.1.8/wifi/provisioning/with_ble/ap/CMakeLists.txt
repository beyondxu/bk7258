set(incs .)
set(srcs ap_main.c dn20_ble.c motor_sdk_driver.c tph_driver.c)

set(priv_req   json)

armino_component_register(SRCS "${srcs}" INCLUDE_DIRS "${incs}" PRIV_REQUIRES "${priv_req}")
