from ahrs_rv32 import cpu,call,state,symbols,struct,bits
cpu.mem_map(0x40000000,0x10000)
def outputs(request):
    cpu.mem_write(state, struct.pack("<4H", *request))
    call("hal_motor_set_all", state)
    return struct.unpack("<4H", cpu.mem_read(symbols["s_motor_duty"], 8))

for n in (0, 1, 2, 3, 120, 140, 500, 1999, 2000, 65535):
    for m in (0, 1, 2, 3, 120, 121, 122, 1998, 1999, 2000, 65535):
        a,b,c,d = outputs([n,m,120,120])
        assert a <= min(2000,n) and b <= min(2000,m)
        assert min(2000,n)-a <= 4 and min(2000,m)-b <= 4
        assert not a or not b or abs(a-b) >= 4
        assert (c,d)==(120,120)
        assert cpu.mem_read(0x40005000,1)[0] & 0x28 == (8 if a else 0) | (32 if b else 0)
        if a: assert struct.unpack("<H",cpu.mem_read(0x4000500a,2))[0]==a
        if b: assert struct.unpack("<H",cpu.mem_read(0x40005012,2))[0]==b
call("hal_motor_disarm_all")
assert cpu.mem_read(0x40005000,1)[0] & 0x28 == 0
print("PASS: hardware register duties, separation and hard-off")
cpu.mem_write(symbols["g_fc_cfg"]+15,bytes(range(4)))
cpu.mem_write(symbols["g_fc_cfg"]+107,struct.pack("<H",120))
cpu.mem_write(state,bytes(256))
call("flight_ctrl_init",bits(800))
for throttle in (0,50,51,100,200,349,350,351,1000):
    cpu.mem_write(state+6,struct.pack("<H",throttle))
    call("flight_ctrl_update",state,state+32,state+64,7600,bits(.00125),1,1,state+128)
    actual=struct.unpack("<4H",cpu.mem_read(state+140,8))
    expected=round(120+1880*min(throttle,350)/1000)
    assert all(abs(x-expected)<=1 for x in actual),(throttle,actual,expected)
print("PASS: failsafe throttle at idle, below and above 35%")

# Verify the sign of yaw torque on all four logical motors in the actual image.
cfg = symbols["g_fc_cfg"]
cpu.mem_write(cfg+67, struct.pack("<f", 2.0))  # rate_yaw.kp
cpu.mem_write(cfg+103, struct.pack("<f", 240.0))  # max_rate_yaw_dps
for props_out in (0, 1):
    cpu.mem_write(cfg+19, bytes([props_out]))
    for yaw in (-250, 250):
        call("flight_ctrl_init", bits(800))
        cpu.mem_write(state, struct.pack("<hhhH", 0, 0, yaw, 500))
        call("flight_ctrl_update",state,state+32,state+64,7600,bits(.00125),1,0,state+128)
        actual = struct.unpack("<4H",cpu.mem_read(state+140,8))
        offset = (1 if yaw > 0 else -1) * (1 if props_out else -1) * 120
        assert actual == (1060+offset,1060-offset,1060-offset,1060+offset), (props_out,yaw,actual)
print("PASS: props-in and props-out yaw signs, both yaw directions")
