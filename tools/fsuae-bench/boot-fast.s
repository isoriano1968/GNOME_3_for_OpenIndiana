| Like boot.s, but the timed loop is first copied to fast RAM from
| AllocMem(MEMF_FAST) and run there: code in chip RAM is slow for the JIT.
	.text
	.ascii	"DOS"
	.byte	0
	.long	0
	.long	880
start:
	lea	0xdff000,%a0
	move.w	#372,0x32(%a0)
	movea.l	4.w,%a6
	move.l	#bodyend-body,%d0
	moveq	#5,%d1			| MEMF_PUBLIC|MEMF_FAST
	jsr	-198(%a6)		| AllocMem()
	movea.l	%d0,%a3
	lea	body(%pc),%a1
	movea.l	%a3,%a2
	move.w	#(bodyend-body)/2-1,%d0
copy:	move.w	(%a1)+,(%a2)+
	dbra	%d0,copy
	jsr	-636(%a6)		| CacheClearU(): the copied code is fresh
	jmp	(%a3)
body:
	lea	0xdff000,%a0
	move.w	#0x0153,0x30(%a0)	| 'S'
	move.l	#100000000,%d0
	moveq	#1,%d1
	moveq	#7,%d2
	moveq	#3,%d3
loop:
	add.l	%d1,%d2
	eor.l	%d2,%d3
	rol.l	#3,%d3
	subq.l	#1,%d0
	bne.s	loop
wait:	btst	#5,0x18(%a0)
	beq.s	wait
	move.w	#0x0145,0x30(%a0)	| 'E'
hang:	bra.s	hang
bodyend:
