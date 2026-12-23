package org.themoonpeople.chronicletwo.demo;

/** How a Monica is to be drawn: the player's own, another player's or a ghost's. */
final class DemoPose {
    static final int TRAIL = 14;

    float x, y, z, yaw, speed, moveYaw, stride, time, part, unhurt, sword = DemoRoom.MAX_SWORD;
    DemoRoom.Act act = DemoRoom.Act.MOVE;
    int combo;
    // The way of the blade's near and far end lately.
    final float[] trail = new float[TRAIL * 6];
    int trailAt, trailUsed;

    void set(DemoRoom room) {
        x = room.x;
        y = room.y;
        z = room.z;
        yaw = room.yaw;
        speed = room.speed;
        moveYaw = room.moveYaw;
        stride = room.stride;
        time = room.time;
        part = room.part;
        unhurt = room.unhurt;
        sword = room.sword;
        act = room.act;
        combo = room.combo;
    }
}
