#include "ahci.h"
#include "pmm.h"
#include "vmm.h"

#define PCI_CONFIG_ADDRESS 0x0cf8u
#define PCI_CONFIG_DATA    0x0cfcu
#define PCI_COMMAND_MEMORY 0x0002u
#define PCI_COMMAND_MASTER 0x0004u
#define AHCI_GHC_AE        0x80000000u
#define AHCI_GHC_IE        0x00000002u
#define AHCI_PCMD_ST       0x00000001u
#define AHCI_PCMD_FRE      0x00000010u
#define AHCI_PCMD_FR       0x00004000u
#define AHCI_PCMD_CR       0x00008000u
#define AHCI_PTFD_BSY      0x00000080u
#define AHCI_PTFD_DRQ      0x00000008u
#define AHCI_PXIS_CLEAR    0xffffffffu
#define AHCI_PXSERR_CLEAR  0xffffffffu
#define AHCI_PXCMD_TIMEOUT 20000000u
#define AHCI_DMA_LIMIT     0x100000000ULL
#define AHCI_SECTOR_SIZE   512u
#define ATA_CMD_IDENTIFY   0xecu
#define ATA_SIG_ATA        0x00000101u
#define FIS_TYPE_REG_H2D   0x27u
#define FIS_CMD            0x80u

struct ahci_hba_port {
    volatile uint32_t clb;
    volatile uint32_t clbu;
    volatile uint32_t fb;
    volatile uint32_t fbu;
    volatile uint32_t is;
    volatile uint32_t ie;
    volatile uint32_t cmd;
    volatile uint32_t reserved0;
    volatile uint32_t tfd;
    volatile uint32_t sig;
    volatile uint32_t ssts;
    volatile uint32_t sctl;
    volatile uint32_t serr;
    volatile uint32_t sact;
    volatile uint32_t ci;
    volatile uint32_t sntf;
    volatile uint32_t fbs;
    volatile uint32_t reserved1[11];
    volatile uint32_t vendor[4];
} __attribute__((packed));

struct ahci_hba_memory {
    volatile uint32_t cap;
    volatile uint32_t ghc;
    volatile uint32_t is;
    volatile uint32_t pi;
    volatile uint32_t vs;
    volatile uint32_t ccc_ctl;
    volatile uint32_t ccc_ports;
    volatile uint32_t em_loc;
    volatile uint32_t em_ctl;
    volatile uint32_t cap2;
    volatile uint32_t bohc;
    uint8_t reserved[0x74];
    uint8_t vendor[0x60];
    struct ahci_hba_port ports[AHCI_MAX_PORTS];
} __attribute__((packed));

struct ahci_command_header {
    uint16_t flags;
    uint16_t prdt_length;
    volatile uint32_t prd_byte_count;
    uint32_t command_table_base;
    uint32_t command_table_base_upper;
    uint32_t reserved[4];
} __attribute__((packed));

struct ahci_prdt {
    uint32_t data_base;
    uint32_t data_base_upper;
    uint32_t reserved;
    uint32_t byte_count_and_interrupt;
} __attribute__((packed));

struct ahci_command_table {
    uint8_t command_fis[64];
    uint8_t atapi_command[16];
    uint8_t reserved[48];
    struct ahci_prdt prdt[1];
} __attribute__((packed));

struct ahci_fis_reg_h2d {
    uint8_t fis_type;
    uint8_t flags;
    uint8_t command;
    uint8_t feature_low;
    uint8_t lba0;
    uint8_t lba1;
    uint8_t lba2;
    uint8_t device;
    uint8_t lba3;
    uint8_t lba4;
    uint8_t lba5;
    uint8_t feature_high;
    uint8_t count_low;
    uint8_t count_high;
    uint8_t icc;
    uint8_t control;
    uint8_t reserved[4];
} __attribute__((packed));

static struct ahci_controller_info controller_info;
static volatile struct ahci_hba_memory *hba;
static uint64_t hhdm_base;
static uint64_t command_list_phys[AHCI_MAX_PORTS];
static uint64_t received_fis_phys[AHCI_MAX_PORTS];
static uint64_t command_table_phys[AHCI_MAX_PORTS];
static uint64_t identify_buffer_phys[AHCI_MAX_PORTS];
static volatile struct ahci_hba_port *port_registers[AHCI_MAX_PORTS];

static inline void outl(uint16_t port, uint32_t value) {
    __asm__ volatile ("outl %0, %1" : : "a"(value), "Nd"(port));
}
static inline uint32_t inl(uint16_t port) {
    uint32_t value;
    __asm__ volatile ("inl %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}
static uint32_t pci_read32(const struct pci_device_info *d, uint8_t off) {
    uint32_t a=0x80000000u|((uint32_t)d->bus<<16)|
      ((uint32_t)d->device<<11)|((uint32_t)d->function<<8)|(off&0xfcu);
    outl(PCI_CONFIG_ADDRESS,a); return inl(PCI_CONFIG_DATA);
}
static void pci_write32(const struct pci_device_info *d,uint8_t off,uint32_t v) {
    uint32_t a=0x80000000u|((uint32_t)d->bus<<16)|
      ((uint32_t)d->device<<11)|((uint32_t)d->function<<8)|(off&0xfcu);
    outl(PCI_CONFIG_ADDRESS,a); outl(PCI_CONFIG_DATA,v);
}
static void zero_bytes(volatile uint8_t *p,uint64_t n) {
    for(uint64_t i=0;i<n;++i)p[i]=0;
}
static void copy_ata_string(char *dst,const volatile uint16_t *src,
                            uint32_t words,uint32_t max_chars) {
    uint32_t pos=0;
    for(uint32_t i=0;i<words && pos+1<max_chars;i++) {
        uint16_t w=src[i];
        char a=(char)(w>>8),b=(char)(w&0xffu);
        dst[pos++]=(a>=32 && a<=126)?a:' ';
        if(pos+1<max_chars)dst[pos++]=(b>=32 && b<=126)?b:' ';
    }
    while(pos>0 && dst[pos-1]==' ')--pos;
    dst[pos]=0;
}
static int wait_port_cmd_clear(volatile struct ahci_hba_port *p,
                                uint32_t mask) {
    for(uint32_t i=0;i<AHCI_PXCMD_TIMEOUT;i++) {
        if((p->cmd&mask)==0)return 1;
        __asm__ volatile("pause");
    }
    return 0;
}
static int wait_port_tfd_clear(volatile struct ahci_hba_port *p,
                               uint32_t mask) {
    for(uint32_t i=0;i<AHCI_PXCMD_TIMEOUT;i++) {
        if((p->tfd&mask)==0)return 1;
        __asm__ volatile("pause");
    }
    return 0;
}
static int port_stop(volatile struct ahci_hba_port *p) {
    p->cmd &= ~AHCI_PCMD_ST;
    if(!wait_port_cmd_clear(p,AHCI_PCMD_CR))return 0;
    p->cmd &= ~AHCI_PCMD_FRE;
    if(!wait_port_cmd_clear(p,AHCI_PCMD_FR))return 0;
    return 1;
}
static int identify_port(uint32_t number,volatile struct ahci_hba_port *p) {
    uint64_t cl=pmm_alloc_page_below(AHCI_DMA_LIMIT);
    uint64_t fb=pmm_alloc_page_below(AHCI_DMA_LIMIT);
    uint64_t ct=pmm_alloc_page_below(AHCI_DMA_LIMIT);
    uint64_t id=pmm_alloc_page_below(AHCI_DMA_LIMIT);
    if(!cl||!fb||!ct||!id)return -1;
    command_list_phys[number]=cl; received_fis_phys[number]=fb;
    command_table_phys[number]=ct; identify_buffer_phys[number]=id;
    port_registers[number]=p;
    /*
     * These pages belong to PMM-managed RAM, not firmware memory or MMIO.
     * vmm_map_physical() intentionally maps read-only; use the writable
     * Limine HHDM mapping for CPU initialization and device DMA buffers.
     */
    uint64_t clv=hhdm_base+cl,fbv=hhdm_base+fb;
    uint64_t ctv=hhdm_base+ct,idv=hhdm_base+id;
    if(clv<cl||fbv<fb||ctv<ct||idv<id)return -2;
    zero_bytes((volatile uint8_t *)(uintptr_t)clv,4096);
    zero_bytes((volatile uint8_t *)(uintptr_t)fbv,4096);
    zero_bytes((volatile uint8_t *)(uintptr_t)ctv,4096);
    zero_bytes((volatile uint8_t *)(uintptr_t)idv,4096);
    p->clb=(uint32_t)cl;p->clbu=(uint32_t)(cl>>32);
    p->fb=(uint32_t)fb;p->fbu=(uint32_t)(fb>>32);
    p->is=AHCI_PXIS_CLEAR;p->serr=AHCI_PXSERR_CLEAR;
    p->ie=0;
    p->cmd |= AHCI_PCMD_FRE;
    p->cmd |= AHCI_PCMD_ST;
    volatile struct ahci_command_header *headers=
      (volatile struct ahci_command_header *)(uintptr_t)clv;
    headers[0].flags=(uint16_t)(sizeof(struct ahci_fis_reg_h2d)/4u);
    headers[0].prdt_length=1;
    headers[0].prd_byte_count=0;
    headers[0].command_table_base=(uint32_t)ct;
    headers[0].command_table_base_upper=(uint32_t)(ct>>32);
    volatile struct ahci_command_table *table=
      (volatile struct ahci_command_table *)(uintptr_t)ctv;
    struct ahci_fis_reg_h2d *fis=(struct ahci_fis_reg_h2d *)(void *)table->command_fis;
    fis->fis_type=FIS_TYPE_REG_H2D; fis->flags=FIS_CMD;
    fis->command=ATA_CMD_IDENTIFY; fis->device=0;
    table->prdt[0].data_base=(uint32_t)id;
    table->prdt[0].data_base_upper=(uint32_t)(id>>32);
    table->prdt[0].byte_count_and_interrupt=AHCI_SECTOR_SIZE-1u;
    if((p->tfd&(AHCI_PTFD_BSY|AHCI_PTFD_DRQ))!=0) {
      if(!wait_port_tfd_clear(p,AHCI_PTFD_BSY|AHCI_PTFD_DRQ))return -3;
    }
    p->ci=1u;
    for(uint32_t spin=0;spin<AHCI_PXCMD_TIMEOUT;spin++) {
      if((p->ci&1u)==0)break;
      if((p->is&(1u<<30))!=0)return -4;
      __asm__ volatile("pause");
      if(spin+1u==AHCI_PXCMD_TIMEOUT)return -5;
    }
    volatile uint16_t *words=(volatile uint16_t *)(uintptr_t)idv;
    uint64_t sectors=(uint64_t)words[60]|((uint64_t)words[61]<<16);
    if((words[83]&(1u<<10))!=0) {
      sectors=(uint64_t)words[100]|((uint64_t)words[101]<<16)|
              ((uint64_t)words[102]<<32)|((uint64_t)words[103]<<48);
    }
    struct ahci_port_info *info=&controller_info.ports[number];
    info->capacity_sectors=sectors;
    info->flush_cache_supported=(uint8_t)((words[82]&(1u<<5))!=0);
    info->flush_cache_ext_supported=(uint8_t)((words[83]&(1u<<12))!=0);
    info->identified=1;
    copy_ata_string(info->serial,&words[10],10,21);
    copy_ata_string(info->model,&words[27],20,41);
    ++controller_info.identified_ports;
    return 0;
}
int ahci_init(const struct pci_device_info *device, uint64_t hhdm_offset) {
    zero_bytes((volatile uint8_t *)&controller_info, sizeof(controller_info));
    hba=0;
    hhdm_base=hhdm_offset;
    if(hhdm_base==0)return -5;
    if(!device||device->class_code!=1||device->subclass!=6||
       device->programming_interface!=1)return -1;
    uint32_t command=pci_read32(device,0x04);
    pci_write32(device,0x04,command|PCI_COMMAND_MEMORY|PCI_COMMAND_MASTER);
    uint32_t bar5=pci_read32(device,0x24);
    if((bar5&1u)!=0||(bar5&6u)==4u)return -2;
    uint64_t base=(uint64_t)(bar5&~0x0fu);
    if(base==0||base>=PMM_MAX_PHYS)return -3;
    uint64_t mapped=vmm_map_mmio(base);
    if(!mapped || !vmm_map_mmio(base + 0x1000ULL))return -4;
    hba=(volatile struct ahci_hba_memory *)(uintptr_t)mapped;
    controller_info.mmio_physical=base;
    controller_info.version=hba->vs;
    controller_info.implemented_ports=hba->pi;
    hba->ghc |= AHCI_GHC_AE;
    for(uint32_t i=0;i<AHCI_MAX_PORTS;i++) {
      if((hba->pi&(1u<<i))==0)continue;
      volatile struct ahci_hba_port *p=&hba->ports[i];
      uint32_t ssts=p->ssts;
      uint32_t det=ssts&0x0fu,ipm=(ssts>>8)&0x0fu;
      uint32_t sig=p->sig;
      if(det!=3u||ipm!=1u||sig!=ATA_SIG_ATA)continue;
      struct ahci_port_info *info=&controller_info.ports[i];
      info->port_number=(uint8_t)i;info->present=1;info->signature=sig;
      ++controller_info.detected_ports;
      if(!port_stop(p))continue;
      (void)identify_port(i,p);
    }
    return 0;
}
const struct ahci_controller_info *ahci_get_info(void) {
    return &controller_info;
}

int ahci_read_sector(uint32_t port_number, uint64_t lba, uint8_t *buffer) {
    if (port_number >= AHCI_MAX_PORTS || buffer == 0) return -1;
    const struct ahci_port_info *info = &controller_info.ports[port_number];
    volatile struct ahci_hba_port *p = port_registers[port_number];
    if (!info->identified || p == 0 || identify_buffer_phys[port_number] == 0)
        return -2;
    if (lba >= info->capacity_sectors || lba > 0x0000ffffffffffffULL)
        return -3;
    if (!wait_port_tfd_clear(p, AHCI_PTFD_BSY | AHCI_PTFD_DRQ)) return -4;

    uint64_t data_phys = identify_buffer_phys[port_number];
    uint64_t data_virt = hhdm_base + data_phys;
    uint64_t table_virt = hhdm_base + command_table_phys[port_number];
    uint64_t list_virt = hhdm_base + command_list_phys[port_number];
    if (data_virt < data_phys || table_virt < command_table_phys[port_number] ||
        list_virt < command_list_phys[port_number]) return -5;

    zero_bytes((volatile uint8_t *)(uintptr_t)data_virt, AHCI_SECTOR_SIZE);
    volatile struct ahci_command_header *headers =
        (volatile struct ahci_command_header *)(uintptr_t)list_virt;
    volatile struct ahci_command_table *table =
        (volatile struct ahci_command_table *)(uintptr_t)table_virt;
    struct ahci_fis_reg_h2d *fis =
        (struct ahci_fis_reg_h2d *)(void *)table->command_fis;

    headers[0].flags = (uint16_t)(sizeof(struct ahci_fis_reg_h2d) / 4u);
    headers[0].prdt_length = 1;
    headers[0].prd_byte_count = 0;
    table->command_fis[0] = 0;
    fis->fis_type = FIS_TYPE_REG_H2D;
    fis->flags = FIS_CMD;
    fis->command = 0x25u; /* READ DMA EXT, one 512-byte sector. */
    fis->feature_low = 0;
    fis->feature_high = 0;
    fis->lba0 = (uint8_t)lba;
    fis->lba1 = (uint8_t)(lba >> 8);
    fis->lba2 = (uint8_t)(lba >> 16);
    fis->device = 1u << 6;
    fis->lba3 = (uint8_t)(lba >> 24);
    fis->lba4 = (uint8_t)(lba >> 32);
    fis->lba5 = (uint8_t)(lba >> 40);
    fis->count_low = 1;
    fis->count_high = 0;
    table->prdt[0].data_base = (uint32_t)data_phys;
    table->prdt[0].data_base_upper = (uint32_t)(data_phys >> 32);
    table->prdt[0].reserved = 0;
    table->prdt[0].byte_count_and_interrupt =
        (AHCI_SECTOR_SIZE - 1u) | 0x80000000u;

    p->is = AHCI_PXIS_CLEAR;
    p->serr = AHCI_PXSERR_CLEAR;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    p->ci = 1u;
    uint32_t completed = 0;
    for (uint32_t spin = 0; spin < AHCI_PXCMD_TIMEOUT; ++spin) {
        if ((p->ci & 1u) == 0) {
            completed = 1;
            break;
        }
        if ((p->is & (1u << 30)) != 0) return -6;
        __asm__ volatile("pause");
    }
    if (!completed) return -7;
    if ((p->is & (1u << 30)) != 0 || (p->tfd & 1u) != 0) return -8;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);

    volatile uint8_t *source = (volatile uint8_t *)(uintptr_t)data_virt;
    for (uint32_t i = 0; i < AHCI_SECTOR_SIZE; ++i) buffer[i] = source[i];
    return 0;
}



int ahci_flush_cache(uint32_t port_number) {
    if (port_number >= AHCI_MAX_PORTS) return -1;
    const struct ahci_port_info *info = &controller_info.ports[port_number];
    volatile struct ahci_hba_port *p = port_registers[port_number];
    if (!info->identified || p == 0) return -2;
    uint8_t command;
    if (info->flush_cache_ext_supported) command = 0xeau;
    else if (info->flush_cache_supported) command = 0xe7u;
    else return -3;
    if (!wait_port_tfd_clear(p, AHCI_PTFD_BSY | AHCI_PTFD_DRQ)) return -4;

    uint64_t table_virt = hhdm_base + command_table_phys[port_number];
    uint64_t list_virt = hhdm_base + command_list_phys[port_number];
    if (table_virt < command_table_phys[port_number] ||
        list_virt < command_list_phys[port_number]) return -5;
    volatile struct ahci_command_header *headers =
        (volatile struct ahci_command_header *)(uintptr_t)list_virt;
    volatile struct ahci_command_table *table =
        (volatile struct ahci_command_table *)(uintptr_t)table_virt;
    zero_bytes((volatile uint8_t *)table, sizeof(*table));
    headers[0].flags = (uint16_t)(sizeof(struct ahci_fis_reg_h2d) / 4u);
    headers[0].prdt_length = 0;
    headers[0].prd_byte_count = 0;
    struct ahci_fis_reg_h2d *fis =
        (struct ahci_fis_reg_h2d *)(void *)table->command_fis;
    fis->fis_type = FIS_TYPE_REG_H2D;
    fis->flags = FIS_CMD;
    fis->command = command;

    p->is = AHCI_PXIS_CLEAR;
    p->serr = AHCI_PXSERR_CLEAR;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    p->ci = 1u;
    uint32_t completed = 0;
    for (uint32_t spin = 0; spin < AHCI_PXCMD_TIMEOUT; ++spin) {
        if ((p->ci & 1u) == 0) {
            completed = 1;
            break;
        }
        if ((p->is & (1u << 30)) != 0) return -6;
        __asm__ volatile("pause");
    }
    if (!completed) return -7;
    if ((p->is & (1u << 30)) != 0 || (p->tfd & 1u) != 0) return -8;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    return 0;
}

int ahci_write_sector(uint32_t port_number, uint64_t lba,
                      const uint8_t *buffer) {
    if (port_number >= AHCI_MAX_PORTS || buffer == 0) return -1;
    const struct ahci_port_info *info = &controller_info.ports[port_number];
    volatile struct ahci_hba_port *p = port_registers[port_number];
    if (!info->identified || p == 0 || identify_buffer_phys[port_number] == 0)
        return -2;
    if (lba >= info->capacity_sectors || lba > 0x0000ffffffffffffULL)
        return -3;
    if (!wait_port_tfd_clear(p, AHCI_PTFD_BSY | AHCI_PTFD_DRQ)) return -4;

    uint64_t data_phys = identify_buffer_phys[port_number];
    uint64_t data_virt = hhdm_base + data_phys;
    uint64_t table_virt = hhdm_base + command_table_phys[port_number];
    uint64_t list_virt = hhdm_base + command_list_phys[port_number];
    if (data_virt < data_phys || table_virt < command_table_phys[port_number] ||
        list_virt < command_list_phys[port_number]) return -5;

    volatile uint8_t *destination = (volatile uint8_t *)(uintptr_t)data_virt;
    for (uint32_t i = 0; i < AHCI_SECTOR_SIZE; ++i)
        destination[i] = buffer[i];

    volatile struct ahci_command_header *headers =
        (volatile struct ahci_command_header *)(uintptr_t)list_virt;
    volatile struct ahci_command_table *table =
        (volatile struct ahci_command_table *)(uintptr_t)table_virt;
    struct ahci_fis_reg_h2d *fis =
        (struct ahci_fis_reg_h2d *)(void *)table->command_fis;

    headers[0].flags = (uint16_t)(sizeof(struct ahci_fis_reg_h2d) / 4u);
    headers[0].prdt_length = 1;
    headers[0].prd_byte_count = 0;
    table->command_fis[0] = 0;
    fis->fis_type = FIS_TYPE_REG_H2D;
    fis->flags = FIS_CMD;
    fis->command = 0x35u; /* WRITE DMA EXT, one 512-byte sector. */
    fis->feature_low = 0;
    fis->feature_high = 0;
    fis->lba0 = (uint8_t)lba;
    fis->lba1 = (uint8_t)(lba >> 8);
    fis->lba2 = (uint8_t)(lba >> 16);
    fis->device = 1u << 6;
    fis->lba3 = (uint8_t)(lba >> 24);
    fis->lba4 = (uint8_t)(lba >> 32);
    fis->lba5 = (uint8_t)(lba >> 40);
    fis->count_low = 1;
    fis->count_high = 0;
    table->prdt[0].data_base = (uint32_t)data_phys;
    table->prdt[0].data_base_upper = (uint32_t)(data_phys >> 32);
    table->prdt[0].reserved = 0;
    table->prdt[0].byte_count_and_interrupt =
        (AHCI_SECTOR_SIZE - 1u) | 0x80000000u;

    p->is = AHCI_PXIS_CLEAR;
    p->serr = AHCI_PXSERR_CLEAR;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    p->ci = 1u;
    uint32_t completed = 0;
    for (uint32_t spin = 0; spin < AHCI_PXCMD_TIMEOUT; ++spin) {
        if ((p->ci & 1u) == 0) {
            completed = 1;
            break;
        }
        if ((p->is & (1u << 30)) != 0) return -6;
        __asm__ volatile("pause");
    }
    if (!completed) return -7;
    if ((p->is & (1u << 30)) != 0 || (p->tfd & 1u) != 0) return -8;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    return ahci_flush_cache(port_number);
}
