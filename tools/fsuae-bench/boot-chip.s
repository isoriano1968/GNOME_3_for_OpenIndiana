| Boot block benchmark: serial 'S', 100M iterations of an integer loop,
| serial 'E', then spin.  Timed outside by watching FS-UAE's serial file.
	.text
	.ascii	"DOS"
	.byte	0
	.long	0		| checksum, filled in below
	.long	880		| root block
start:
	lea	0xdff000,%a0
	move.w	#372,0x32(%a0)	| SERPER: 9600 baud (PAL)
	move.w	#0x0153,0x30(%a0)	| SERDAT: stop bit + 'S'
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
	lea	0xdff000,%a0
wait:	btst	#5,0x18(%a0)	| SERDATR: transmit buffer empty?
	beq.s	wait
	move.w	#0x0145,0x30(%a0)	| SERDAT: stop bit + 'E'
hang:	bra.s	hang
