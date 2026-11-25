/* gens64: the physical CD drive as the emulation core sees it (cd_sys.c): the ASPI functions of the
   platform (Gens.exe: cd_aspi.cpp; gens-movietest: none). The part of cd_aspi.h the core needs, without
   the Windows types; the prototypes are the same. docs/core-split.md. */
#ifndef GENS64_CD_DRIVE_H
#define GENS64_CD_DRIVE_H

#ifdef __cplusplus
extern "C" {
#endif

struct tagSRB32_ExecSCSICmd;
typedef int (*CD_Drive_PostProc) (struct tagSRB32_ExecSCSICmd *);

#define OPEN_TRAY   2
#define CLOSE_TRAY  3

int ASPI_Init(void);
int ASPI_End(void);
void ASPI_Reset_Drive(char *buf);
int ASPI_Lock(int flock);
int ASPI_Star_Stop_Unit(int op, int imm, int async, CD_Drive_PostProc PostProc);
int ASPI_Stop_Play_Scan(int async, CD_Drive_PostProc PostProc);
int ASPI_Seek(int pos, int async, CD_Drive_PostProc PostProc);
int ASPI_Stop_CDD_c1_COMP(struct tagSRB32_ExecSCSICmd *s);
int ASPI_Fast_Seek_COMP(struct tagSRB32_ExecSCSICmd *s);
int ASPI_Seek_CDD_c4_COMP(struct tagSRB32_ExecSCSICmd *s);
int ASPI_Close_Tray_CDD_cC_COMP(struct tagSRB32_ExecSCSICmd *s);
int ASPI_Open_Tray_CDD_cD_COMP(struct tagSRB32_ExecSCSICmd *s);
void ASPI_Flush_Cache_CDC(void);
void ASPI_Read_One_LBA_CDC(void);
void Wait_Read_Complete(void);

#ifdef __cplusplus
}
#endif

#endif
