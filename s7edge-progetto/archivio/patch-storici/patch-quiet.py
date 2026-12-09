p = "/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg/Drivers/BringupTestDxe/BringupTest.c"
c = open(p).read()
c = c.replace("if (!mFpsDone && mTick >= 70) {", "if (!mFpsDone && mTick >= 70000) {")
c = c.replace("if (mTick == 110) {", "if (mTick == 110000) {").replace("if (mTick == 140) {", "if (mTick == 140000) {")
open(p, "w").write(c)
print("ok")
