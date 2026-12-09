# ROS 2 Jazzy on IndraOS-Light

IndraOS-Light ships **without** ROS 2 to keep the base image lean. The rootfs is
Ubuntu 24.04 (noble) arm64, which is exactly the platform ROS 2 Jazzy targets,
so the official binary packages install normally.

## Option A — on the board (recommended)

```bash
ssh root@indra.local
indra-install-ros2
# then
source /opt/ros/jazzy/setup.bash
ros2 --help
```

`indra-install-ros2` adds the ROS apt repository and installs
`ros-jazzy-ros-base` (core stack only, no GUI).

## Option B — via boot config

1. First add the ROS repository on the board once (or bake it into a custom image):

   ```bash
   curl -sSL https://raw.githubusercontent.com/ros/rosdistro/master/ros.key \
     -o /usr/share/keyrings/ros-archive-keyring.gpg
   echo "deb [arch=arm64 signed-by=/usr/share/keyrings/ros-archive-keyring.gpg] http://packages.ros.org/ros2/ubuntu noble main" \
     > /etc/apt/sources.list.d/ros2.list
   ```

2. On the FAT boot partition set:

   ```ini
   EXTRA_PACKAGES=ros-jazzy-ros-base
   ```

3. Reboot. The install runs in the background and logs to
   `/var/log/indra-extra.log`; it is marked done in `/etc/indra.extra.done`.

## 1 GB RAM guidance

* Use `ros-jazzy-ros-base` (not `desktop`).
* Avoid RViz/Gazebo on a 1 GB Pi; run visualization on your PC and use DDS over
  the network (configure `ROS_DOMAIN_ID` / `RMW_IMPLEMENTATION` as usual).
* Add swap for builds:

  ```bash
  fallocate -l 1G /swapfile
  chmod 600 /swapfile
  mkswap /swapfile
  swapon /swapfile
  echo '/swapfile none swap sw 0 0' >> /etc/fstab
  ```

* For heavy `colcon build`, prefer cross-building on a faster aarch64 machine
  or an x86 host with `--march`/docker, then copy the install tree.

## Verification

```bash
source /opt/ros/jazzy/setup.bash
ros2 run demo_nodes_cpp talker     # terminal 1
ros2 run demo_nodes_cpp listener   # terminal 2 (same domain)
```

## Removing it

```bash
apt-get remove --purge 'ros-jazzy-*'
rm -rf /opt/ros
```
