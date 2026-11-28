% SPDX-License-Identifier: MIT
function tracker_replay
% Compare stock filtering on the recorded looks of the six benchmark targets.
root = fileparts(fileparts(fileparts(mfilename('fullpath'))));
work = fullfile(root,'out','tracker_replay');
dest = fullfile(root,'results','TRACKER-REPLAY');
if ~isfolder(dest), mkdir(dest); end
runs = readtable(fullfile(work,'extract','runs.csv'),'TextType','string');
assert(height(runs)==120 && height(unique(runs(:,{'target','run'})))==120);
assert(numel(unique(runs.exe_sha256))==1 && numel(unique(runs.commit))==1);
samples = cell(height(runs),1);
for i = 1:height(runs)
    if ismissing(runs.confirm_us(i)), continue; end
    fprintf('Replaying T%d run %d\n',runs.target(i),runs.run(i));
    path = fullfile(work,'extract',runs.file(i));
    samples{i} = replayRun(path,runs.confirm_us(i),runs.target(i),runs.run(i));
end
all = vertcat(samples{:});
assert(~isempty(all),'No comparable confirmed looks');
writetable(all,fullfile(work,'per_look.csv'));
details = table;
ratios = table;
rng(20261121,'twister');
for t = 1:6
    target = all(all.target==t,:);
    ratio = pairedRatio(target);
    ratio.target = t;
    ratios = [ratios; ratio]; %#ok<AGROW>
    for segment = ["all","manoeuvre","non_manoeuvre"]
        use = true(height(target),1);
        if segment=="manoeuvre", use = target.man0==1; end
        if segment=="non_manoeuvre", use = target.man0==0; end
        for model = ["sim","B"]
            row = describe(target(use,:),model);
            row.segment = segment; row.target = t; row.estimator = model;
            details = [details; row]; %#ok<AGROW>
        end
    end
end
writetable(details,fullfile(dest,'accuracy.csv'));
writetable(ratios,fullfile(dest,'paired_ratios.csv'));
outcomes = runs(:,{'target','run','confirm_us','terminal_state','cause','end_reason'});
outcomes.confirmed_looks = zeros(height(runs),1);
outcomes.finite_B = zeros(height(runs),1);
for i = 1:height(runs)
    s = all(all.target==runs.target(i) & all.run==runs.run(i),:);
    outcomes.confirmed_looks(i) = height(s);
    outcomes.finite_B(i) = nnz(isfinite(s.B_p) & isfinite(s.B_v));
end
writetable(outcomes,fullfile(dest,'outcomes.csv'));
figureFile = fullfile(work,'accuracy.png');
fig = figure('Visible','off');
grid = tiledlayout(fig,1,2);
for variable = ["pos_rmse_m","vel_rmse_mps"]
    ax = nexttile(grid);
    d = details(details.segment=="all",:);
    values = [d.(variable)(d.estimator=="sim"),d.(variable)(d.estimator=="B")];
    bar(ax,1:6,values);
    xticks(ax,1:6); xticklabels(ax,{'T1','T2','T3','T4','T5','T6'});
    if variable=="pos_rmse_m", ylabel(ax,'Position RMSE (m)');
    else, ylabel(ax,'Velocity RMSE (m/s)'); end
    legend(ax,{'Simulator','Stock IMM'},'Location','best');
end
exportgraphics(fig,figureFile,'Resolution',150);
close(fig);
end

function out = replayRun(path,confirmUs,targetId,runId)
fields = ["look_no","end_us","detected","meas_t_us","meas_r_m","meas_b_rad", ...
    "meas_e_rad","sigma_r_m","sigma_b_rad","sigma_e_rad","rho_be","domain_warn", ...
    "truth_t_us","man0","est_err_pos_m","est_err_vel_mps","nees6", ...
    "truth_p_e_m","truth_p_n_m","truth_p_u_m","truth_v_e_mps","truth_v_n_mps","truth_v_u_mps"];
opt = detectImportOptions(path);
opt.SelectedVariableNames = cellstr(fields);
bools = {'detected','man0'};
opt = setvartype(opt,setdiff(opt.SelectedVariableNames,bools),'double');
opt = setvartype(opt,bools,'string');
a = sortrows(readtable(path,opt),'look_no');
hit = ismember(lower(a.detected),["true","1"]);
params = struct('Frame','spherical','HasAzimuth',true,'HasElevation',true, ...
    'HasRange',true,'HasVelocity',false);
order = [1 3 5 2 4 6];
B = []; last = NaN;
n = height(a);
est = nan(n,6); nees = nan(n,1);
truth = a{:,cellstr(fields(end-5:end))};
for j = 1:n
    if hit(j)
        time = a.meas_t_us(j);
        [z,R] = measurement(a(j,:));
        obs = params;
        if a.domain_warn(j)==1
            if isempty(B), continue; end
            obs.HasAzimuth = false; obs.HasElevation = false;
            z = z(3); R = R(3,3);
        end
        if isempty(B)
            d = objectDetection(time/1e6,z,'MeasurementNoise',R,'MeasurementParameters',obs);
            B = initekfimm(d);
        else
            assert(time>last,'Non-increasing update time');
            predict(B,(time-last)/1e6);
            if numel(z)~=size(B.MeasurementNoise,1)
                for k = 1:numel(B.TrackingFilters)
                    setMeasurementSizes(B.TrackingFilters{k},numel(z),numel(z));
                end
            end
            B.MeasurementNoise = R;
            correct(B,z,obs);
        end
        last = time;
    end
    if isempty(B) || a.end_us(j)<confirmUs, continue; end
    at = a.truth_t_us(j);
    if ~isfinite(at), continue; end
    if at == last
        x = B.State; P = B.StateCovariance;
    else
        assert(at>last,'Truth time precedes current posterior');
        tmp = clone(B);
        [x,P] = predict(tmp,(at-last)/1e6);
    end
    x = x(order); P = P(order,order);
    est(j,:) = x(:)';
    e = x(:)-truth(j,:)';
    if all(isfinite(P),'all') && all(isfinite(e))
        [L,flag] = chol((P+P')/2,'lower');
        if flag==0, nees(j) = norm(L\e)^2; end
    end
end
err = est-truth;
out = table(repmat(targetId,n,1),repmat(runId,n,1),a.look_no,a.truth_t_us,hit, ...
    double(ismember(lower(a.man0),["true","1"])),a.est_err_pos_m,a.est_err_vel_mps,a.nees6, ...
    vecnorm(err(:,1:3),2,2),vecnorm(err(:,4:6),2,2),nees, ...
    'VariableNames',{'target','run','look','time_us','hit','man0','sim_p','sim_v','sim_nees','B_p','B_v','B_nees'});
out.man0(ismissing(a.man0)) = NaN;
out = out(a.end_us>=confirmUs,:);
end

function [z,R] = measurement(row)
% Sensor coordinates are bearing clockwise from north, elevation, and range.
% Toolbox spherical azimuth is counterclockwise from east and uses degrees.
z = [mod(90-rad2deg(row.meas_b_rad)+180,360)-180;rad2deg(row.meas_e_rad);row.meas_r_m];
b = rad2deg(row.sigma_b_rad); e = rad2deg(row.sigma_e_rad);
be = -row.rho_be*b*e;
R = [b*b be 0;be e*e 0;0 0 row.sigma_r_m^2];
end

function row = describe(s,model)
p = s.(model+"_p"); v = s.(model+"_v"); q = s.(model+"_nees");
ok = isfinite(p) & isfinite(v);
q = q(isfinite(q)); n = numel(q);
band = [NaN NaN];
if n, band = 2*gammaincinv([.025 .975],3*n)/n; end
row = table(height(s),nnz(ok),sqrt(mean(p(ok).^2)),sqrt(mean(v(ok).^2)), ...
    prctile(p(ok),95),n,mean(q),band(1),band(2),'VariableNames', ...
    {'looks','n_accuracy','pos_rmse_m','vel_rmse_mps','pos_p95_m','n_nees','mean_nees6','iid_lower','iid_upper'});
end

function row = pairedRatio(s)
% Resample runs in pairs. Sum squared errors before taking an RMSE.
sums = zeros(20,4);
counts = zeros(20,1);
for k = 0:19
    x = s{s.run==k,{'sim_p','B_p','sim_v','B_v'}};
    complete = all(isfinite(x),2);
    sums(k+1,:) = sum(x(complete,:).^2,1);
    counts(k+1) = nnz(complete);
end
ss = sum(sums,1);
point = sqrt(ss([1 3])./ss([2 4]));
idx = randi(20,20,10000);
boot = zeros(10000,2);
for k = 1:10000
    ss = sum(sums(idx(:,k),:),1);
    boot(k,:) = sqrt(ss([1 3])./ss([2 4]));
end
ci = prctile(boot,[2.5 97.5],1);
row = table(nnz(counts),sum(counts),point(1),ci(1,1),ci(2,1),point(2),ci(1,2),ci(2,2), ...
    'VariableNames',{'runs_with_pairs','paired_looks','position_ratio','position_lo','position_hi','velocity_ratio','velocity_lo','velocity_hi'});
end
