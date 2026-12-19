// gens64: no physical CD drive (cd_drive.h: the ASPI functions cd_sys.c calls for a disc in a drive),
// for the programs other than Gens.exe (gens-movietest, gens-fltk). Disc images work without it.
#include "cd_drive.h"

// ---- the platform's CD drive: cd_aspi.h (cd_sys.c calls it for a physical disc) ----

// a physical CD drive (ASPI): none
extern "C" {
int ASPI_Init(void) { return 0; }
int ASPI_End(void) { return 0; }
// no drive, so no disc: Sega CD > Boot Sega CD without a disc (gens-fltk) starts the BIOS's own screen
extern int CD_Present;
void ASPI_Reset_Drive(char *buf)
{
	CD_Present = 0;
	if (buf)
		for (int i = 0; i < 0x200; i++)
			buf[i] = 0;	// no header: the region of the BIOS by Country (Detect_Country_SegaCD: USA)
}
int ASPI_Lock(int flock) { return 0; }
int ASPI_Star_Stop_Unit(int op, int imm, int async, int (*PostProc) (struct tagSRB32_ExecSCSICmd *)) { return 0; }
int ASPI_Stop_Play_Scan(int async, int (*PostProc) (struct tagSRB32_ExecSCSICmd *)) { return 0; }
int ASPI_Seek(int pos, int async, int (*PostProc) (struct tagSRB32_ExecSCSICmd *)) { return 0; }
int ASPI_Stop_CDD_c1_COMP(struct tagSRB32_ExecSCSICmd *s) { return 0; }
int ASPI_Fast_Seek_COMP(struct tagSRB32_ExecSCSICmd *s) { return 0; }
int ASPI_Seek_CDD_c4_COMP(struct tagSRB32_ExecSCSICmd *s) { return 0; }
int ASPI_Close_Tray_CDD_cC_COMP(struct tagSRB32_ExecSCSICmd *s) { return 0; }
int ASPI_Open_Tray_CDD_cD_COMP(struct tagSRB32_ExecSCSICmd *s) { return 0; }
void ASPI_Flush_Cache_CDC(void) {}
void ASPI_Read_One_LBA_CDC(void) {}
void Wait_Read_Complete(void) {}
}
