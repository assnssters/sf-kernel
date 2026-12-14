#include "io.h"

/* Translate Linux asm-generic numbers to SF's common Linux dispatcher.
 * Store nr+1 so an empty slot never aliases read(2). */
#define CALL(a,b) [a]=(b)+1
static const u16 calls[]={
    CALL(19,290),CALL(279,319),CALL(122,203),CALL(123,204),CALL(168,309),CALL(179,99),CALL(227,26),
    CALL(90,125),CALL(91,126),CALL(144,106),CALL(146,105),CALL(147,117),CALL(149,119),CALL(158,115),CALL(159,116),
    CALL(17,79),CALL(20,291),CALL(21,233),CALL(22,281),CALL(23,32),CALL(24,292),CALL(25,72),CALL(29,16),
    CALL(32,73),CALL(34,258),CALL(35,263),CALL(36,266),CALL(37,265),CALL(38,264),CALL(39,166),CALL(40,165),
    CALL(43,137),CALL(44,138),CALL(45,76),CALL(46,77),CALL(48,269),CALL(49,80),CALL(50,81),CALL(52,91),
    CALL(53,268),CALL(54,260),CALL(55,93),CALL(56,257),CALL(57,3),CALL(59,293),CALL(61,217),CALL(62,8),
    CALL(63,0),CALL(64,1),CALL(65,19),CALL(66,20),CALL(67,17),CALL(68,18),CALL(71,40),CALL(72,270),
    CALL(73,271),CALL(78,267),CALL(79,262),CALL(80,5),CALL(81,162),CALL(82,74),CALL(83,75),CALL(84,277),
    CALL(85,283),CALL(86,286),CALL(87,287),
    CALL(88,280),CALL(93,60),CALL(94,231),CALL(96,218),CALL(98,202),CALL(99,273),CALL(100,274),CALL(101,35),
    CALL(103,38),CALL(113,228),CALL(114,229),CALL(115,230),CALL(124,24),CALL(129,62),CALL(130,200),
    CALL(131,234),CALL(133,130),CALL(134,13),CALL(135,14),CALL(136,127),CALL(139,15),CALL(148,118),CALL(150,120),CALL(154,109),
    CALL(155,121),CALL(156,124),CALL(157,112),CALL(160,63),CALL(166,95),CALL(167,157),CALL(169,96),
    CALL(172,39),CALL(173,110),CALL(174,102),CALL(175,107),CALL(176,104),CALL(177,108),CALL(178,186),
    CALL(198,41),CALL(199,53),CALL(200,49),CALL(201,50),CALL(202,43),CALL(203,42),CALL(204,51),CALL(205,52),
    CALL(206,44),CALL(207,45),CALL(208,54),CALL(209,55),CALL(210,48),CALL(211,46),CALL(212,47),CALL(214,12),
    CALL(215,11),CALL(216,25),CALL(220,56),CALL(221,59),CALL(222,9),CALL(226,10),CALL(242,288),CALL(260,61),
    CALL(261,302),CALL(276,316),CALL(278,318),CALL(285,326),CALL(291,332),CALL(293,334),CALL(439,439)
};
void arm_call(Frame *frame) {
    u64 *x=frame->x,nr=x[8];
    Syscall call={nr<COUNT(calls) && calls[nr]?calls[nr]-1u:UINT32_MAX,x[0],x[1],x[2],x[3],x[4],x[5]};
    if (nr==220) { call.r10=x[4]; call.r8=x[3]; } /* clone TLS and child_tid */
    if (nr==56) {
        /* ARM assigns O_DIRECTORY, O_NOFOLLOW, O_DIRECT and O_LARGEFILE differently. */
        call.rdx=(x[2]&~0x3c000ull)|((x[2]&0xc000)<<2)|((x[2]&0x30000)>>2);
    }
    linux_call(&call);
    if (nr!=139 && current->state!=IO_WAIT) x[0]=call.rax;
}

typedef struct {
    SignalInfo info;
    u64 flags,link,stack,stack_flags,stack_size,mask[16],align;
    u64 fault,x[31],sp,pc,pstate,pad2;
    u32 magic,size,fpsr,fpcr;
    u8 fp[512],reserved[4096-528];
} SignalFrame;
_Static_assert(offsetof(SignalFrame,fault)==304 && offsetof(SignalFrame,magic)==592,"rt_sigframe");
void arm_deliver(unsigned idx,Action *a,u64 restore,const SignalInfo *info) {
    Frame *f=&current->frame;
    SignalFrame sf={.info=*info,.stack_flags=2,.mask={restore},
                    .sp=f->rsp,.pc=f->rip,.pstate=f->flags,.magic=0x46508001,.size=528,.fpsr=f->fpsr,.fpcr=f->fpcr};
    if (idx==10 || idx==3) {
        sf.fault=sf.info.value=idx==10?SYSREG(far_el1):f->rip;
        sf.info.code=1;
    }
    memcpy(sf.x,f->x,sizeof(sf.x)); memcpy(sf.fp,current->fp,sizeof(sf.fp));
    u64 sp=(f->rsp-sizeof(sf))&~15ull;
    if (!vm_check(current->vm,a->handler,4,REQUIRE_EXEC) || !copyout(sp,&sf,sizeof(sf))) {
        task_exit(139,true); return;
    }
    current->sigmask|=a->mask;
    if (!(a->flags&0x40000000)) current->sigmask|=1ull<<idx;
    current->sigmask&=~((1ull<<8)|(1ull<<18));
    if (a->flags&0x80000000) current->actions[idx].handler=0;
    f->rsp=sp; f->rip=a->handler; f->x[0]=idx+1; f->x[1]=sp; f->x[2]=sp+128;
    f->x[30]=a->flags&0x04000000?a->restorer:STACK_TOP;
}
int signal_return(void) {
    Frame *f=&current->frame;
    SignalFrame sf;
    if (!copyin(&sf,f->rsp,sizeof(sf)) || sf.pc>=USER_TOP || sf.sp>=USER_TOP ||
        sf.magic!=0x46508001 || sf.size!=528) return -E_FAULT;
    current->sigmask=sf.mask[0]&~((1ull<<8)|(1ull<<18));
    memcpy(f->x,sf.x,sizeof(sf.x)); memcpy(current->fp,sf.fp,sizeof(sf.fp));
    f->rip=sf.pc; f->rsp=sf.sp; f->flags=sf.pstate&0xf0000000;
    f->fpsr=sf.fpsr; f->fpcr=sf.fpcr;
    return 0;
}
