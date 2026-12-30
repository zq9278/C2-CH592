import * as THREE from '../../node_modules/three/build/three.module.js';

/**
 * True 3D WebGL Quadcopter Renderer for C2-FC20-CH592 V2.0 (190mm X-Frame)
 * - Accurate PCB layout: WS2812 nose LED (+X), PCB Antenna on Left (-Y), J9/J10 on Right (+Y)
 * - Physical motor map: M1=FL(CW), M2=RL(CCW), M3=FR(CCW), M4=RR(CW)
 * - Live spinning propellers + speed-dependent rotor blur + interactive orbit camera
 */
export class QuadScene3D {
  constructor(container) {
    this.container = container;
    this.width = container.clientWidth || 640;
    this.height = container.clientHeight || 390;

    this.scene = new THREE.Scene();
    this.camera = new THREE.PerspectiveCamera(42, this.width / this.height, 0.1, 100);
    this.renderer = new THREE.WebGLRenderer({ antialias: true, alpha: true });
    this.renderer.setSize(this.width, this.height);
    this.renderer.setPixelRatio(Math.min(window.devicePixelRatio || 1, 2));
    container.insertBefore(this.renderer.domElement, container.firstChild);

    /* Orbit state */
    this.camDist = 5.95;
    this.camTheta = 0.62;
    this.camPhi = 0.74;
    this.camMode = 'iso'; // 'iso' | 'top' | 'chase'
    this.dragging = false;
    this.lastX = 0;
    this.lastY = 0;

    /* Live telemetry targets */
    this.rollDeg = 0;
    this.pitchDeg = 0;
    this.yawDeg = 0;
    this.motors = [0, 0, 0, 0];
    this.fcState = 2;

    this._setupLightsAndGrid();
    this._buildQuadModel();
    this._bindCameraControls();
    this._updateCameraPos();

    this._resizeObs = new ResizeObserver(() => this.resize());
    this._resizeObs.observe(container);
  }

  _setupLightsAndGrid() {
    this.scene.add(new THREE.AmbientLight(0xe2ecff, 1.95));
    const keyLight = new THREE.DirectionalLight(0xffffff, 2.2);
    keyLight.position.set(4, 8, 5);
    this.scene.add(keyLight);

    const rimLight = new THREE.PointLight(0x00e5ff, 2.2, 18);
    rimLight.position.set(-4, 3, -4);
    this.scene.add(rimLight);

    /* Reference plane */
    const grid = new THREE.GridHelper(30, 50, 0x758dd0, 0xa9bce0);
    grid.position.y = -1.35;
    grid.material.opacity = 0.2;
    grid.material.transparent = true;
    this.scene.add(grid);
  }

  _buildQuadModel() {
    // Stylized proportions based on the FC20 190 mm print preview.
    const root = this.quadRoot = new THREE.Group();
    this.scene.add(root);
    const material = (color, metalness = .25, roughness = .38) =>
      new THREE.MeshStandardMaterial({ color, metalness, roughness });
    const carbon = material(0x26354c), trim = material(0x607798);
    const alloy = material(0xdce7fa, .53), rubber = material(0x111a2a);
    const gold = material(0xffb645, .46), board = material(0x103942);
    const mesh = (geo, mat, x, y, z, parent = root) => {
      const obj = new THREE.Mesh(geo, mat);
      obj.position.set(x, y, z);
      parent.add(obj);
      return obj;
    };
    const box = (w,h,d,...args) => mesh(new THREE.BoxGeometry(w,h,d), ...args);
    const cylinder = (r,h,...args) => mesh(new THREE.CylinderGeometry(r,r,h,32), ...args);
    const hoop = (r,t,...args) => {
      const obj = mesh(new THREE.TorusGeometry(r,t,8,96), ...args);
      obj.rotation.x = Math.PI / 2;
      return obj;
    };
    const polar = (r,a,y) => new THREE.Vector3(r*Math.cos(a),y,r*Math.sin(a));
    const pipe = (points,r,mat) => mesh(new THREE.TubeGeometry(
      new THREE.CatmullRomCurve3(points), 14, r, 6, false),mat,0,0,0);

    hoop(1.95,.036,carbon,0,.015,0);
    hoop(1.95,.009,trim,0,.05,0);
    hoop(1.14,.041,carbon,0,-.105,0);
    for (let i=0;i<12;i++) {
      const a=(i+.5)*Math.PI/6;
      const sign=i%2 ? -1 : 1;
      pipe([polar(1.14,a,-.105),polar(1.39,a+.053*sign,-.09),
            polar(1.73,a+.046*sign,.002),polar(1.95,a,.015)],.024,carbon);
      if (i%3===1) {
        const {x,z}=polar(1.95,a,0);
        cylinder(.065,.108,carbon,x,.014,z);
        cylinder(.032,.012,alloy,x,.073,z);
      }
    }
    for (const sign of [-1,1]) {
      box(.105,.086,2.3,carbon,0,-.115,0).rotation.y=sign*Math.PI/4;
      box(.45,.08,1.46,rubber,sign*.14,-.28,0);
      box(.046,.07,1.56,alloy,sign*.37,-.31,0);
      box(.8,.045,.12,carbon,0,-.334,sign*.52);
    }
    box(.95,.065,.95,board,0,.027,0);
    box(.32,.066,.3,rubber,-.055,.091,.025);
    box(.155,.047,.155,rubber,.26,.085,-.075);
    for (const side of [-1,1]) {
      for (let i=0;i<10;i++) {
        box(.036,.019,.067,gold,.065*i-.29,.068,side*.412);
        box(.02,.017,.042,alloy,.028*i-.18,.075,side*.167+.025);
      }
      for (const end of [-1,1]) {
        cylinder(.047,.195,trim,side*.387,-.017,end*.387);
        cylinder(.032,.026,alloy,side*.387,.088,end*.387);
        box(.04,.005,.009,rubber,side*.387,.103,end*.387);
      }
      box(.13,.115,.22,alloy,.44,.118,side*.18);
      box(.015,.064,.154,rubber,.509,.12,side*.18);
    }
    for (let i=0;i<7;i++) {
      box(.115,.009,.016,gold,-.392,.065,i*.071-.225);
      if (i<6) box(.016,.009,.071,gold,i%2?-.442:-.342,.065,i*.071-.19);
    }
    this.noseMat=material(0xffffff);
    box(.2,.09,.09,this.noseMat,0,.116,-.444);
    this.noseLight=new THREE.PointLight(0xffffff,.28,.66);
    this.noseLight.position.set(0,.2,-.44);
    root.add(this.noseLight);
    const nose=material(0xff6a16);
    mesh(new THREE.TorusGeometry(1.95,.043,10,16,.36),nose,0,.015,0)
      .rotation.set(Math.PI/2,0,-Math.PI/2-.18);
    // +X (FRD) points toward -Z in the scene.
    mesh(new THREE.ConeGeometry(.105,.21,3),nose,0,.08,-1.8).rotation.x=-Math.PI/2;

    // Swept blades with a tapered chord and a rounded leading edge.
    const profile = new THREE.Shape();
    profile.moveTo(0,-.033);
    profile.bezierCurveTo(.18,-.042,.38,-.15,.64,-.066);
    profile.quadraticCurveTo(.696,-.04,.648,.017);
    profile.bezierCurveTo(.47,.1,.31,.027,0,.037);
    const blade=new THREE.ExtrudeGeometry(profile,{depth:.012,bevelThickness:.004,
      bevelSize:.004,bevelSegments:2,curveSegments:10});
    blade.rotateX(-Math.PI/2);
    this.propGroups=[];
    const motorPositions=[[-1,-1],[-1,1],[1,-1],[1,1]];
    motorPositions.forEach(([sx,sz])=>{
      const x=sx*.805,z=sz*.805,dir=sx*sz;
      const accent=material(dir>0?0x405fff:0x00a8b8);
      cylinder(.15,.37,carbon,x,.015,z);
      cylinder(.125,.19,alloy,x,.202,z);
      cylinder(.128,.056,accent,x,.248,z);
      cylinder(.064,.088,rubber,x,.322,z);
      for (let k=0;k<8;k++) {
        const p=polar(.145,k*Math.PI/4,0);
        cylinder(.014,.218,trim,x+p.x,.045,z+p.z);
      }
      const grp=new THREE.Group();
      grp.position.set(x,.353,z);
      root.add(grp);
      const propMat=material(dir>0?0x3048db:0x008f9e,.32);
      propMat.transparent=true;
      const blurMat=new THREE.MeshBasicMaterial({color:accent.color,transparent:true,
        depthWrite:false,side:THREE.DoubleSide,opacity:0});
      const disc=mesh(new THREE.CircleGeometry(.666,72),blurMat,x,.35,z);
      disc.rotation.x=-Math.PI/2;
      const trail=blurMat.clone();
      for (let k=0;k<2;k++) {
        const b=mesh(blade,propMat,0,0,0,grp);
        b.rotation.y=k*Math.PI;
        b.scale.z=dir;
        const arc=mesh(new THREE.RingGeometry(.615,.659,32,1,k*Math.PI,1.55),trail,0,.018,0,grp);
        arc.rotation.x=-Math.PI/2;
      }
      cylinder(.078,.061,carbon,x,.385,z);
      cylinder(.049,.02,alloy,x,.422,z);
      cylinder(.019,.022,rubber,x,.425,z);
      this.propGroups.push({grp,dir,disc,propMat,trail});
    });
  }

  _bindCameraControls() {
    const dom = this.renderer.domElement;
    dom.addEventListener('mousedown', (e) => {
      this.dragging = true;
      this.camMode = 'iso';
      this.lastX = e.clientX;
      this.lastY = e.clientY;
    });
    window.addEventListener('mouseup', () => { this.dragging = false; });
    window.addEventListener('mousemove', (e) => {
      if (!this.dragging) return;
      this.camTheta -= (e.clientX - this.lastX) * 0.008;
      this.camPhi = Math.max(0.18, Math.min(1.48, this.camPhi - (e.clientY - this.lastY) * 0.008));
      this.lastX = e.clientX;
      this.lastY = e.clientY;
      this._updateCameraPos();
    });
    dom.addEventListener('wheel', (e) => {
      e.preventDefault();
      this.camDist = Math.max(2.8, Math.min(9.5, this.camDist + e.deltaY * 0.004));
      this._updateCameraPos();
    }, { passive: false });
  }

  setCameraPreset(mode) {
    this.camMode = mode;
    if (mode === 'iso')   { this.camTheta = 0.62; this.camPhi = 0.74; this.camDist = 5.95; }
    if (mode === 'top')   { this.camTheta = 0.00; this.camPhi = 0.16; this.camDist = 6.2; }
    if (mode === 'chase') { this.camTheta = 0.00; this.camPhi = 1.15; this.camDist = 5.9; }
    this._updateCameraPos();
  }

  _updateCameraPos() {
    const x = this.camDist * Math.sin(this.camPhi) * Math.sin(this.camTheta);
    const y = this.camDist * Math.cos(this.camPhi);
    const z = this.camDist * Math.sin(this.camPhi) * Math.cos(this.camTheta);
    this.camera.position.set(x, y, z);
    this.camera.lookAt(0, 0, 0);
  }

  updateTelemetry(rollDeg, pitchDeg, yawDeg, motors, fcState) {
    this.rollDeg  = rollDeg || 0;
    this.pitchDeg = pitchDeg || 0;
    this.yawDeg   = yawDeg || 0;
    this.motors   = motors || [0, 0, 0, 0];
    this.fcState  = fcState ?? 2;
  }

  resize() {
    const w = this.container.clientWidth;
    const h = this.container.clientHeight;
    if (w < 10 || h < 10) return;
    this.width = w;
    this.height = h;
    this.camera.aspect = w / h;
    this.camera.updateProjectionMatrix();
    this.renderer.setSize(w, h);
  }

  render(nowMs) {
    /* Map FRD Euler (roll right +, pitch nose-up +, yaw CW +) to Three.js Y-Up (-Z forward) */
    const d2r = Math.PI / 180;
    const targetEuler = new THREE.Euler(
      this.pitchDeg * d2r,
      this.camMode === 'chase' ? 0 : -this.yawDeg * d2r,
      -this.rollDeg * d2r,
      'YXZ'
    );
    const targetQ = new THREE.Quaternion().setFromEuler(targetEuler);
    const dt = Math.max(0, Math.min(.05, (nowMs - (this.lastFrame ?? nowMs - 16)) / 1000));
    this.lastFrame = nowMs;
    this.quadRoot.quaternion.slerp(targetQ, 1 - Math.exp(-50 * dt));

    /* Subtle hover bob when armed */
    const avgM = (this.motors[0] + this.motors[1] + this.motors[2] + this.motors[3]) / 8000;
    this.quadRoot.position.y = avgM > 0.05 ? Math.sin(nowMs * 0.004) * 0.08 * avgM : 0;

    /* Update WS2812 Nose LED color by FC state */
    let ledHex = 0x00e5ff;
    if (this.fcState === 3) ledHex = 0x00e676;       // ARMED -> bright green
    else if (this.fcState === 1) ledHex = 0xffab00;  // CALIB -> amber
    else if (this.fcState >= 4) ledHex = 0xff3b5c;   // FAILSAFE / FAULT -> red
    this.noseMat.color.setHex(ledHex);
    this.noseMat.emissive.setHex(ledHex);
    this.noseLight.color.setHex(ledHex);

    // Visual speed is scaled for legibility, not a measured RPM.
    this.propGroups.forEach(({grp,dir,disc,propMat,trail},i) => {
      const power = THREE.MathUtils.clamp((this.motors[i] || 0) / 2000,0,1);
      grp.scale.z = this.propsOut ? -1 : 1;
      grp.rotation.y -= dir * grp.scale.z * dt * power * 34;
      disc.material.opacity = power * .24;
      propMat.opacity = 1 - power * .66;
      trail.opacity = power * .64;
    });

    this.renderer.render(this.scene, this.camera);
  }
}
