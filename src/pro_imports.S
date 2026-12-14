	.set noreorder

#include "pspimport.s"

/* NIDs copied from the PRO-B10 tag of PSP-Archive/procfw:
 * SystemControl/libs/libpspsystemctrl_kernel/SystemCtrlForKernel.S */
	IMPORT_START "SystemCtrlForKernel",0x00090000
	IMPORT_FUNC  "SystemCtrlForKernel",0x159AF5CC,sctrlHENFindFunction
	IMPORT_FUNC  "SystemCtrlForKernel",0x1C90BECB,sctrlHENSetStartModuleHandler
	IMPORT_FUNC  "SystemCtrlForKernel",0xBA21998E,sctrlSEGetUmdFile

	IMPORT_START "InitForKernel",0x00010000
	IMPORT_FUNC  "InitForKernel",0x7233B5BC,gbrApplicationType
	IMPORT_FUNC  "InitForKernel",0x7A2333AD,gobtInitApiType
	IMPORT_FUNC  "InitForKernel",0xA6E71B93,gbrInitFileName
	IMPORT_FUNC  "InitForKernel",0x27932388,gbrBootFrom

	IMPORT_START "sceRtc_driver",0x00010000
	IMPORT_FUNC  "sceRtc_driver",0x9012B140,gbrRtcGetCurrentClockLocalTime
	IMPORT_FUNC  "sceRtc_driver",0x3F7AD767,gobtRtcGetCurrentTick
