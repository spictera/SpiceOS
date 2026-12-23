/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */
#ifndef PFS_DISK_H
#define PFS_DISK_H

#define PFS_MAGIC 0x50465330 // "PFS0"
#define BLOCK_SIZE 512
#define MAX_NAMELEN 32

/* Volymens SuperBlock (ligger alltid på block 0 eller 1) */
typedef struct 
{
	unsigned int   sb_magic;
	unsigned int   sb_version;
	unsigned long  sb_total_blocks;
	unsigned long  sb_free_blocks;
	unsigned long  sb_root_dir_block; // Pekare till rotkatalogen
	unsigned char  sb_volume_name[MAX_NAMELEN];
	unsigned char  sb_pad[456];		// Fyll ut till 512 bytes
} PFSSuperBlock;

/* Inod (Index Node) - Beskriver en fil eller katalog */
typedef enum 
{ 
	PFS_TYPE_FREE = 0, 
	PFS_TYPE_FILE = 1, 
	PFS_TYPE_DIR = 2 
} pfs_type_t;

typedef struct 
{
	unsigned int   in_magic;	     // Validering
	unsigned int   in_type;	             // Fil eller katalog?
	unsigned long  in_size;	             // Storlek i bytes
	unsigned long  in_blocks;	     // Antal allokerade block
	unsigned long  in_direct[12];        // Direktblock (12 * 512B = 6KB direktmappat)
	unsigned long  in_indirect;          // Pekare till ett block fyllt med fler blocknummer
	unsigned char  in_name[MAX_NAMELEN];
	unsigned char  in_pad[360];          // Fyll ut till 512 bytes
} PFSInode;

/* Katalog-entitet (Directory Entry) */
typedef struct 
{
	unsigned long de_inode_block;
	unsigned char de_name[MAX_NAMELEN];
} PFSDirEntry;

#define MAX_DIR_ENTRIES (BLOCK_SIZE / sizeof(PFSDirEntry)) // 512 / 40 = 12 stycken per block

typedef struct 
{
	PFSDirEntry entries[MAX_DIR_ENTRIES];
} PFSDirBlock;

#endif

