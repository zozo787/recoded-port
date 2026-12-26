/* Included before every source of the converted build. CodeWarrior aligns
   64-bit members to 4 bytes (OSThread's state is at 0x64, after a context
   that ends with them), as i386 does; WebAssembly would take 8. No structure
   asks for more than 4. */
#pragma pack(4)
